// SPDX-License-Identifier: GPL-2.0-or-later
// Cortex-M4 real-time I/Q channelizer & constellation frame sampler.
// Uses -fs/4 quarter-rate translation so HackRF's hardware DC spike is completely
// rejected before plotting the complex I/Q plane.

#include "iq_constellation_ipc.hpp"
#include "standalone_baseband.hpp"

#include "dsp_decimate.hpp"
#include "dsp_fir_taps.hpp"

#include <array>
#include <cstdint>

namespace {

inline int32_t fast_mag(int32_t i, int32_t q) {
    const int32_t ai = (i < 0) ? -i : i;
    const int32_t aq = (q < 0) ? -q : q;
    return (ai > aq) ? (ai + (aq >> 1)) : (aq + (ai >> 1));
}

inline int8_t clamp_s8(int32_t v) {
    if (v > 127) return 127;
    if (v < -127) return -127;
    return static_cast<int8_t>(v);
}

class IqConstellationProcessor : public standalone_bb::Processor {
   public:
    IqConstellationProcessor() {
        apply_bandwidth(IqConstellationIPC::kBw200k);

        if (auto* ipc = standalone_bb::ipc<IqConstellationIPC>()) {
            last_config_seq_ = ipc->config_seq;
            apply_bandwidth(ipc->bw_index);
            gain_mode_ = ipc->gain_mode;
            avg_count_ = sanitize_avg(ipc->avg_count);
            vector_mode_ = (ipc->vector_mode != 0U);
        }
    }

    void on_signal() override {
        auto* ipc = standalone_bb::ipc<IqConstellationIPC>();
        if (!ipc) return;

        if (ipc->config_seq != last_config_seq_) {
            last_config_seq_ = ipc->config_seq;
            pending_bw_ = ipc->bw_index;
            pending_gain_ = ipc->gain_mode;
            pending_avg_ = sanitize_avg(ipc->avg_count);
            pending_vec_ = (ipc->vector_mode != 0U);
            reconfig_pending_ = true;
        }
    }

    void execute(const buffer_c8_t& buffer) override {
        if (reconfig_pending_) {
            reconfig_pending_ = false;
            if (pending_bw_ != current_bw_) {
                apply_bandwidth(pending_bw_);
            }
            gain_mode_ = pending_gain_;
            avg_count_ = pending_avg_;
            vector_mode_ = pending_vec_;
            reset_capture();
        }

        // Check raw ADC saturation (clipping turns FM circles into squares)
        for (size_t i = 0; i < buffer.count; i += 16U) {
            const int8_t re = buffer.p[i].real();
            const int8_t im = buffer.p[i].imag();
            if (re >= 124 || re <= -124 || im >= 124 || im <= -124) {
                ++clip_hits_;
            }
        }

        // Channelize & decimate from 3.072 MHz using FS/4 down-shift
        buffer_c16_t channel = run_decimation(buffer);
        if (!channel.p || channel.count == 0U) {
            return;
        }

        // Track channel amplitude & smooth AGC peak envelope
        int32_t blk_peak = 0;
        uint32_t blk_mag_sum = 0;
        const size_t stat_step = (channel.count >= 64U) ? (channel.count >> 5) : 1U;
        uint32_t stat_cnt = 0;
        for (size_t i = 0; i < channel.count; i += stat_step) {
            const int32_t m = fast_mag(channel.p[i].real(), channel.p[i].imag());
            if (m > blk_peak) blk_peak = m;
            blk_mag_sum += static_cast<uint32_t>(m);
            ++stat_cnt;
        }
        const int32_t blk_avg = (stat_cnt > 0U) ? static_cast<int32_t>(blk_mag_sum / stat_cnt) : 0;

        rf_smooth_ += (blk_avg - rf_smooth_) >> 3;
        if (blk_peak > agc_peak_) {
            // Fast attack
            agc_peak_ += (blk_peak - agc_peak_) >> 2;
        } else {
            // Gentle release so pulsed/OOK signals don't jump wildly
            agc_peak_ += (blk_peak - agc_peak_) >> 5;
        }
        if (agc_peak_ < 1) agc_peak_ = 1;

        // Collect smartly rate-limited / boxcar-averaged I/Q points for the next frame
        ++blocks_since_publish_;

        if (vector_mode_) {
            // Vector mode: wait until frame interval (~45 ms) approaches, then grab 256 contiguous averaged points
            if (!capturing_vec_) {
                if (blocks_since_publish_ >= 56U) {
                    capturing_vec_ = true;
                    collected_ = 0U;
                    avg_acc_i_ = 0;
                    avg_acc_q_ = 0;
                    avg_rem_ = 0U;
                }
            }
            if (capturing_vec_) {
                for (size_t i = 0; i < channel.count && collected_ < IqConstellationIPC::kFramePoints; ++i) {
                    avg_acc_i_ += channel.p[i].real();
                    avg_acc_q_ += channel.p[i].imag();
                    if (++avg_rem_ >= avg_count_) {
                        raw_i_[collected_] = static_cast<int16_t>(avg_acc_i_ / static_cast<int32_t>(avg_count_));
                        raw_q_[collected_] = static_cast<int16_t>(avg_acc_q_ / static_cast<int32_t>(avg_count_));
                        ++collected_;
                        avg_acc_i_ = 0;
                        avg_acc_q_ = 0;
                        avg_rem_ = 0U;
                    }
                }
                if (collected_ >= IqConstellationIPC::kFramePoints) {
                    publish_frame();
                    capturing_vec_ = false;
                }
            }
        } else {
            // Dot mode: spread 256 points smoothly across ~45 ms (64 blocks) with optional N-sample averaging
            const uint32_t target_per_block = 4U;
            uint32_t stride = channel.count / target_per_block;
            if (stride < avg_count_) stride = avg_count_;

            if (channel.count >= avg_count_) {
                uint32_t taken = 0U;
                for (size_t base = 0;
                     base + avg_count_ <= channel.count &&
                     taken < target_per_block &&
                     collected_ < IqConstellationIPC::kFramePoints;
                     base += stride) {
                    int32_t si = 0;
                    int32_t sq = 0;
                    for (uint8_t k = 0; k < avg_count_; ++k) {
                        si += channel.p[base + k].real();
                        sq += channel.p[base + k].imag();
                    }
                    raw_i_[collected_] = static_cast<int16_t>(si / static_cast<int32_t>(avg_count_));
                    raw_q_[collected_] = static_cast<int16_t>(sq / static_cast<int32_t>(avg_count_));
                    ++collected_;
                    ++taken;
                }
            } else {
                // Narrow 6k BW with avg=8: accumulate across blocks
                for (size_t i = 0; i < channel.count && collected_ < IqConstellationIPC::kFramePoints; ++i) {
                    avg_acc_i_ += channel.p[i].real();
                    avg_acc_q_ += channel.p[i].imag();
                    if (++avg_rem_ >= avg_count_) {
                        raw_i_[collected_] = static_cast<int16_t>(avg_acc_i_ / static_cast<int32_t>(avg_count_));
                        raw_q_[collected_] = static_cast<int16_t>(avg_acc_q_ / static_cast<int32_t>(avg_count_));
                        ++collected_;
                        avg_acc_i_ = 0;
                        avg_acc_q_ = 0;
                        avg_rem_ = 0U;
                    }
                }
            }

            if (collected_ >= IqConstellationIPC::kFramePoints && blocks_since_publish_ >= 56U) {
                publish_frame();
            }
        }
    }

   private:
    static uint8_t sanitize_avg(uint8_t v) {
        if (v >= 8U) return 8U;
        if (v >= 4U) return 4U;
        if (v >= 2U) return 2U;
        return 1U;
    }

    void reset_capture() {
        collected_ = 0U;
        blocks_since_publish_ = 0U;
        capturing_vec_ = false;
        avg_acc_i_ = 0;
        avg_acc_q_ = 0;
        avg_rem_ = 0U;
        clip_hits_ = 0U;
    }

    void apply_bandwidth(uint8_t bw) {
        using Shift4 = dsp::decimate::FIRC8xR16x24FS4Decim4::Shift;
        using Shift8 = dsp::decimate::FIRC8xR16x24FS4Decim8::Shift;

        if (bw > IqConstellationIPC::kBw6k) {
            bw = IqConstellationIPC::kBw200k;
        }
        current_bw_ = bw;

        switch (bw) {
            case IqConstellationIPC::kBw750k:
                decim4_0_.configure(taps_200k_wfm_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift4::Down);
                break;
            case IqConstellationIPC::kBw200k:
                decim4_0_.configure(taps_200k_wfm_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift4::Down);
                decim2_1_.configure(taps_200k_wfm_decim_1.taps);
                break;
            case IqConstellationIPC::kBw80k:
                decim4_0_.configure(taps_80k_wfm_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift4::Down);
                decim2_1_.configure(taps_80k_wfm_decim_1.taps);
                decim4_2_.configure(taps_audio_spectrum_decim_4.taps);
                break;
            case IqConstellationIPC::kBw25k:
                decim8_0_.configure(taps_25k0_tetra_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift8::Down);
                decim8_1_.configure(taps_25k0_tetra_decim_1.taps);
                break;
            case IqConstellationIPC::kBw12k5:
                decim8_0_.configure(taps_12k5_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift8::Down);
                decim8_1_.configure(taps_12k5_decim_1.taps);
                break;
            case IqConstellationIPC::kBw6k:
            default:
                decim8_0_.configure(taps_6k0_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift8::Down);
                decim8_1_.configure(taps_6k0_decim_1.taps);
                decim2_1_.configure(taps_audio_wide_halfband_0.taps);
                break;
        }
    }

    buffer_c16_t run_decimation(const buffer_c8_t& src) {
        switch (current_bw_) {
            case IqConstellationIPC::kBw750k:
                return decim4_0_.execute(src, buf_a_);

            case IqConstellationIPC::kBw200k: {
                const auto s0 = decim4_0_.execute(src, buf_a_);
                return decim2_1_.execute(s0, buf_b_);
            }

            case IqConstellationIPC::kBw80k: {
                const auto s0 = decim4_0_.execute(src, buf_a_);
                const auto s1 = decim2_1_.execute(s0, buf_b_);
                return decim4_2_.execute(s1, buf_a_);
            }

            case IqConstellationIPC::kBw25k:
            case IqConstellationIPC::kBw12k5: {
                const auto s0 = decim8_0_.execute(src, buf_a_);
                return decim8_1_.execute(s0, buf_b_);
            }

            case IqConstellationIPC::kBw6k:
            default: {
                const auto s0 = decim8_0_.execute(src, buf_a_);
                const auto s1 = decim8_1_.execute(s0, buf_b_);
                return decim2_1_.execute(s1, buf_a_);
            }
        }
    }

    int32_t current_full_scale() const {
        // Value mapped to +/-100 (outer unit circle on the scope)
        switch (gain_mode_) {
            case IqConstellationIPC::kGain1x:
                return 24000;
            case IqConstellationIPC::kGain2x:
                return 12000;
            case IqConstellationIPC::kGain4x:
                return 6000;
            case IqConstellationIPC::kGain8x:
                return 3000;
            case IqConstellationIPC::kGain16x:
                return 1500;
            case IqConstellationIPC::kGainAuto:
            default: {
                // Keep pure thermal noise floor small in center while scaling real signals onto the unit circle
                int32_t ref = agc_peak_;
                if (ref < 700) ref = 700;
                return ref;
            }
        }
    }

    void publish_frame() {
        auto* ipc = standalone_bb::ipc<IqConstellationIPC>();
        if (!ipc) {
            reset_capture();
            return;
        }

        const uint8_t write_idx = static_cast<uint8_t>(1U - ipc->ready_buf);
        IqPoint* dst = ipc->frames[write_idx];

        const int32_t ref = current_full_scale();
        // Fixed-point Q10 reciprocal so we do 1 division per frame instead of 512
        const int32_t scale_q10 = (100 * 1024) / ref;

        uint32_t r_sum = 0;
        int32_t r_peak = 0;
        uint8_t radii[IqConstellationIPC::kFramePoints];

        for (size_t i = 0; i < IqConstellationIPC::kFramePoints; ++i) {
            const int32_t si = (static_cast<int32_t>(raw_i_[i]) * scale_q10) >> 10;
            const int32_t sq = (static_cast<int32_t>(raw_q_[i]) * scale_q10) >> 10;
            const int8_t qi = clamp_s8(si);
            const int8_t qq = clamp_s8(sq);
            dst[i].i = qi;
            dst[i].q = qq;

            int32_t r = fast_mag(qi, qq);
            if (r > 127) r = 127;
            radii[i] = static_cast<uint8_t>(r);
            r_sum += static_cast<uint32_t>(r);
            if (r > r_peak) r_peak = r;
        }

        // Mean radial deviation -> distinguishes constant-envelope (FM/FSK) vs AM/OOK/PSK
        const int32_t r_mean = static_cast<int32_t>(r_sum >> 8);
        uint32_t dev_sum = 0;
        for (size_t i = 0; i < IqConstellationIPC::kFramePoints; ++i) {
            int32_t d = static_cast<int32_t>(radii[i]) - r_mean;
            if (d < 0) d = -d;
            dev_sum += static_cast<uint32_t>(d);
        }
        uint32_t spread = 0;
        if (r_mean >= 6) {
            spread = ((dev_sum >> 8) * 100U) / static_cast<uint32_t>(r_mean);
            if (spread > 100U) spread = 100U;
        }

        uint32_t rf_pct = static_cast<uint32_t>(rf_smooth_ > 0 ? rf_smooth_ : 0) / 140U;
        if (rf_pct > 100U) rf_pct = 100U;

        uint32_t pk_pct = static_cast<uint32_t>(r_peak);
        if (pk_pct > 100U) pk_pct = 100U;

        ipc->rf_level = static_cast<uint8_t>(rf_pct);
        ipc->peak_pct = static_cast<uint8_t>(pk_pct);
        ipc->spread_pct = static_cast<uint8_t>(spread);
        ipc->clipped = (clip_hits_ >= 16U) ? 1U : 0U;

        __DMB();
        ipc->ready_buf = write_idx;
        ipc->frame_seq = ipc->frame_seq + 1U;
        standalone_bb::signal_host();

        collected_ = 0U;
        blocks_since_publish_ = 0U;
        clip_hits_ = 0U;
    }

    std::array<complex16_t, 512> dst_a_{};
    std::array<complex16_t, 256> dst_b_{};
    const buffer_c16_t buf_a_{dst_a_.data(), dst_a_.size()};
    const buffer_c16_t buf_b_{dst_b_.data(), dst_b_.size()};

    dsp::decimate::FIRC8xR16x24FS4Decim4 decim4_0_{};
    dsp::decimate::FIRC8xR16x24FS4Decim8 decim8_0_{};
    dsp::decimate::FIRC16xR16x16Decim2 decim2_1_{};
    dsp::decimate::FIRC16xR16x32Decim4 decim4_2_{};
    dsp::decimate::FIRC16xR16x32Decim8 decim8_1_{};

    std::array<int16_t, IqConstellationIPC::kFramePoints> raw_i_{};
    std::array<int16_t, IqConstellationIPC::kFramePoints> raw_q_{};

    uint32_t last_config_seq_{0};
    volatile bool reconfig_pending_{false};
    volatile uint8_t pending_bw_{IqConstellationIPC::kBw200k};
    volatile uint8_t pending_gain_{IqConstellationIPC::kGainAuto};
    volatile uint8_t pending_avg_{1U};
    volatile bool pending_vec_{false};

    uint8_t current_bw_{IqConstellationIPC::kBw200k};
    uint8_t gain_mode_{IqConstellationIPC::kGainAuto};
    uint8_t avg_count_{1U};
    bool vector_mode_{false};

    uint32_t collected_{0};
    uint32_t blocks_since_publish_{0};
    uint32_t clip_hits_{0};
    bool capturing_vec_{false};
    int32_t avg_acc_i_{0};
    int32_t avg_acc_q_{0};
    uint8_t avg_rem_{0};

    int32_t rf_smooth_{0};
    int32_t agc_peak_{1200};
};

}  // namespace

int main() {
    static IqConstellationProcessor processor;
    standalone_bb::run(
        processor,
        baseband::Direction::Receive,
        IqConstellationIPC::kBasebandSampleRate,
        true);
    return 0;
}
