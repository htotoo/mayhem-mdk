// SPDX-License-Identifier: GPL-2.0-or-later
// Cortex-M4 dual-mode baseband for Wideband FFT AM Scanner (Airband, MilAir, CB, 10m, SW):
// - SCAN mode: skips PLL settle blocks, runs multi-sweep 256-pt Hann-windowed FFTs
//   at 3.072 MHz (12 kHz/bin) and reports spectrum + trimmed noise floor to M0.
// - LISTEN mode: switches instantaneously (zero reload!) to -fs/4 6 kHz AM voice
//   demodulation with envelope AGC, 300-3000 Hz voice filter, real-time voice/whistle
//   metrics, and 48 kHz I2S DMA.

#include "am_fft_scan_ipc.hpp"
#include "standalone_baseband.hpp"

#include "audio_dma.hpp"
#include "dsp_decimate.hpp"
#include "dsp_fir_taps.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr size_t kN = AmFftScanIPC::kFftBins;  // 256
constexpr float kPi = 3.14159265358979323846f;
constexpr uint32_t kSettleBlocks = 9U;   // 9 * 0.667ms = 6.0 ms MAX2837 PLL + filter settle
constexpr uint32_t kScanFftBlocks = 4U;  // 4 blocks * 2 FFTs = 8 averaged/peaked FFTs (~2.7 ms)

inline float fast_log2f(float x) {
    union {
        float f;
        uint32_t u;
    } v{x};
    const float exp = static_cast<float>(static_cast<int32_t>((v.u >> 23) & 0xFFU) - 127);
    v.u = (v.u & 0x007FFFFFU) | 0x3F800000U;
    return exp + ((-0.344848f * v.f + 2.024665f) * v.f - 1.674877f);
}

inline uint8_t power_to_u8(float p2) {
    // Map [-82 dBFS .. -2 dBFS] -> [0 .. 255] (~0.314 dB/step)
    const float db = 3.0103f * fast_log2f(p2 + 1.0e-10f);
    int32_t v = static_cast<int32_t>((db + 82.0f) * 3.1875f);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return static_cast<uint8_t>(v);
}

inline int16_t clamp_s16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<int16_t>(v);
}

class AmFftScanProcessor : public standalone_bb::Processor {
   public:
    AmFftScanProcessor() {
        init_fft_tables();
        init_am_filters();

        if (auto* ipc = standalone_bb::ipc<AmFftScanIPC>()) {
            last_cmd_seq_ = ipc->cmd_seq;
            active_mode_ = ipc->mode;
            active_hop_tag_ = ipc->hop_tag;
            audio_unmute_ = (ipc->audio_unmute != 0U);
        }
        reset_scan_capture();
    }

    void on_signal() override {
        auto* ipc = standalone_bb::ipc<AmFftScanIPC>();
        if (!ipc) return;

        audio_unmute_ = (ipc->audio_unmute != 0U);

        if (ipc->cmd_seq != last_cmd_seq_) {
            last_cmd_seq_ = ipc->cmd_seq;
            pending_mode_ = ipc->mode;
            pending_hop_tag_ = ipc->hop_tag;
            cmd_pending_ = true;
        }
    }

    void execute(const buffer_c8_t& buffer) override {
        if (cmd_pending_) {
            cmd_pending_ = false;
            const bool mode_changed = (pending_mode_ != active_mode_);
            active_mode_ = pending_mode_;
            active_hop_tag_ = pending_hop_tag_;

            if (active_mode_ == AmFftScanIPC::kModeScan) {
                reset_scan_capture();
            } else {
                if (mode_changed) {
                    reset_am_state();
                }
                listen_settle_ = 6U;  // Skip ~4 ms of PLL transient when locking on
            }
        }

        // Fast ADC clipping detector
        uint32_t clips = 0U;
        for (size_t i = 0; i < buffer.count; i += 32U) {
            const int8_t re = buffer.p[i].real();
            const int8_t im = buffer.p[i].imag();
            if (re >= 124 || re <= -124 || im >= 124 || im <= -124) {
                ++clips;
            }
        }

        if (active_mode_ == AmFftScanIPC::kModeScan) {
            // Keep I2S audio DMA cleanly silent during wideband FFT scanning
            auto dma_buf = audio::dma::tx_empty_buffer();
            if (dma_buf.p && dma_buf.count > 0) {
                std::memset(dma_buf.p, 0, dma_buf.count * sizeof(audio::sample_t));
            }
            process_scan_block(buffer, clips);
        } else {
            process_listen_block(buffer, clips);
        }
    }

   private:
    void init_fft_tables() {
        for (size_t i = 0; i < kN; ++i) {
            const float w = 0.5f * (1.0f - cosf((2.0f * kPi * static_cast<float>(i)) / static_cast<float>(kN - 1U)));
            hann_c8_[i] = w * (1.0f / (128.0f * 128.0f));

            uint8_t r = 0U;
            uint8_t v = static_cast<uint8_t>(i);
            for (int b = 0; b < 8; ++b) {
                r = static_cast<uint8_t>((r << 1) | (v & 1U));
                v >>= 1;
            }
            bitrev_[i] = r;
        }

        for (size_t k = 0; k < kN / 2U; ++k) {
            const float ang = (-2.0f * kPi * static_cast<float>(k)) / static_cast<float>(kN);
            tw_re_[k] = cosf(ang);
            tw_im_[k] = sinf(ang);
        }
    }

    void init_am_filters() {
        using Shift8 = dsp::decimate::FIRC8xR16x24FS4Decim8::Shift;
        decim8_0_.configure(taps_6k0_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift8::Down);
        decim8_1_.configure(taps_6k0_decim_1.taps);
        reset_am_state();
    }

    void reset_am_state() {
        am_carrier_avg_ = 0.002f;
        am_hp_x1_ = 0.0f;
        am_hp_y1_ = 0.0f;
        am_lp1_ = 0.0f;
        am_lp2_ = 0.0f;
        voice_lp1_ = 0.0f;
        voice_lp2_ = 0.0f;
        voice_low_acc_ = 0.0f;
        voice_high_acc_ = 0.0f;
        zcr_count_ = 0U;
        prev_audio_pos_ = false;
        audio_smooth_ = 0;
        listen_blocks_ = 0U;
        listen_clip_hits_ = 0U;
    }

    void reset_scan_capture() {
        scan_settle_left_ = kSettleBlocks;
        scan_fft_blocks_ = 0U;
        scan_published_ = false;
        scan_clip_hits_ = 0U;
        std::memset(fft_pwr_acc_, 0, sizeof(fft_pwr_acc_));
    }

    void run_single_fft(const complex8_t* src) {
        for (size_t i = 0; i < kN; ++i) {
            const uint8_t dst = bitrev_[i];
            const float w = hann_c8_[i];
            fft_re_[dst] = static_cast<float>(src[i].real()) * w;
            fft_im_[dst] = static_cast<float>(src[i].imag()) * w;
        }

        for (size_t stage = 1; stage <= 8; ++stage) {
            const size_t m = 1U << stage;
            const size_t half = m >> 1;
            const size_t tw_step = kN >> stage;

            for (size_t k = 0; k < kN; k += m) {
                size_t tw_i = 0U;
                for (size_t j = 0; j < half; ++j) {
                    const size_t i0 = k + j;
                    const size_t i1 = i0 + half;
                    const float wr = tw_re_[tw_i];
                    const float wi = tw_im_[tw_i];
                    tw_i += tw_step;

                    const float xr = fft_re_[i1];
                    const float xi = fft_im_[i1];
                    const float tr = wr * xr - wi * xi;
                    const float ti = wr * xi + wi * xr;

                    const float ur = fft_re_[i0];
                    const float ui = fft_im_[i0];
                    fft_re_[i0] = ur + tr;
                    fft_im_[i0] = ui + ti;
                    fft_re_[i1] = ur - tr;
                    fft_im_[i1] = ui - ti;
                }
            }
        }

        // Accumulate linear power across multiple FFTs (crushes random noise variance -> ultra-clean peak detection!)
        for (size_t x = 0; x < kN; ++x) {
            const size_t bin = (x + (kN / 2U)) & (kN - 1U);
            const float r = fft_re_[bin];
            const float im = fft_im_[bin];
            fft_pwr_acc_[x] += (r * r + im * im);
        }
    }

    void process_scan_block(const buffer_c8_t& buffer, uint32_t clips) {
        if (scan_published_) {
            // Wait for M0 to either advance to next hop (new cmd_seq) or keep refreshing in Local mode
            if (++scan_idle_cnt_ < 12U) {
                return;
            }
            scan_idle_cnt_ = 0U;
            scan_fft_blocks_ = 0U;
            scan_published_ = false;
            scan_clip_hits_ = 0U;
            std::memset(fft_pwr_acc_, 0, sizeof(fft_pwr_acc_));
        }

        if (scan_settle_left_ > 0U) {
            --scan_settle_left_;
            return;
        }

        scan_clip_hits_ += clips;

        // Run 2 non-overlapping 256-pt FFTs per block -> 8 averaged FFTs across 4 blocks (~2.7 ms)
        if (buffer.count >= 1024U + kN) {
            run_single_fft(buffer.p);
            run_single_fft(buffer.p + 1024U);
        }

        if (++scan_fft_blocks_ >= kScanFftBlocks) {
            publish_scan_frame();
            scan_published_ = true;
            scan_idle_cnt_ = 0U;
        }
    }

    void publish_scan_frame() {
        auto* ipc = standalone_bb::ipc<AmFftScanIPC>();
        if (!ipc) return;

        constexpr float kInvFfts = 1.0f / static_cast<float>(kScanFftBlocks * 2U);
        uint32_t floor_sum = 0U;
        uint32_t floor_cnt = 0U;

        // First convert averaged linear power to 0..255 dBFS scale
        uint8_t vals[kN];
        for (size_t x = 0; x < kN; ++x) {
            vals[x] = power_to_u8(fft_pwr_acc_[x] * kInvFfts);
        }

        // Compute trimmed wideband noise floor (exclude edges and DC zone, ignore top outliers)
        uint32_t rough_sum = 0U;
        uint32_t rough_cnt = 0U;
        for (size_t x = 24; x < kN - 24; ++x) {
            if (x >= 122 && x <= 134) continue;
            rough_sum += vals[x];
            ++rough_cnt;
        }
        const uint32_t rough_mean = (rough_cnt > 0U) ? (rough_sum / rough_cnt) : 50U;

        for (size_t x = 24; x < kN - 24; ++x) {
            if (x >= 122 && x <= 134) continue;
            if (vals[x] <= rough_mean + 16U) {
                floor_sum += vals[x];
                ++floor_cnt;
            }
        }
        const uint8_t floor_u8 = (floor_cnt > 0U) ? static_cast<uint8_t>(floor_sum / floor_cnt)
                                                  : static_cast<uint8_t>(rough_mean);

        std::memcpy(ipc->fft_bins, vals, kN);
        ipc->fft_hop_tag = active_hop_tag_;
        ipc->fft_floor_u8 = floor_u8;
        ipc->fft_clipped = (scan_clip_hits_ >= 6U) ? 1U : 0U;

        __DMB();
        ipc->fft_seq = ipc->fft_seq + 1U;
        standalone_bb::signal_host();
    }

    void process_listen_block(const buffer_c8_t& buffer, uint32_t clips) {
        listen_clip_hits_ += clips;

        // 3.072 MHz -> 384 kHz (-fs/4 shift rejects DC spike!) -> 48 kHz (6 kHz AM channel, 32 samples)
        const auto s0 = decim8_0_.execute(buffer, buf_a_);
        const auto ch = decim8_1_.execute(s0, buf_b_);

        auto dma_buf = audio::dma::tx_empty_buffer();

        if (listen_settle_ > 0U) {
            --listen_settle_;
            if (dma_buf.p && dma_buf.count > 0) {
                std::memset(dma_buf.p, 0, dma_buf.count * sizeof(audio::sample_t));
            }
            return;
        }

        const size_t n = (ch.count < 32U) ? ch.count : 32U;
        const size_t out_n = (dma_buf.p && dma_buf.count <= n) ? dma_buf.count : 0U;

        constexpr float kInv32768 = 1.0f / 32768.0f;
        // 300 Hz HPF at 48 kHz: alpha = 0.9615
        constexpr float kHpAlpha = 0.9615f;
        // ~3.0 kHz 2-stage LPF at 48 kHz: beta = 0.32
        constexpr float kLpBeta = 0.32f;

        float env_sum = 0.0f;
        uint32_t aud_mag_sum = 0U;

        for (size_t i = 0; i < n; ++i) {
            const float fi = static_cast<float>(ch.p[i].real()) * kInv32768;
            const float fq = static_cast<float>(ch.p[i].imag()) * kInv32768;
            const float env = sqrtf(fi * fi + fq * fq);
            env_sum += env;

            // Track AM carrier DC envelope (~40 ms time constant at 48 kHz)
            am_carrier_avg_ += 0.0006f * (env - am_carrier_avg_);

            // Normalized AM modulation depth (built-in voice AGC!)
            const float denom = (am_carrier_avg_ > 0.003f) ? am_carrier_avg_ : 0.003f;
            const float raw_mod = (env - am_carrier_avg_) / denom;

            // 300 Hz high-pass (removes residual DC & rumble)
            const float hp = kHpAlpha * (am_hp_y1_ + raw_mod - am_hp_x1_);
            am_hp_x1_ = raw_mod;
            am_hp_y1_ = hp;

            // 2-pole ~3.0 kHz low-pass (crisp aviation voice band, cuts hiss)
            am_lp1_ += kLpBeta * (hp - am_lp1_);
            am_lp2_ += kLpBeta * (am_lp1_ - am_lp2_);

            // Split into Voice Body (300-1150 Hz) vs Whistle/Hiss (1150-3000 Hz) for real-time spur rejection
            voice_lp1_ += 0.14f * (am_lp2_ - voice_lp1_);
            voice_lp2_ += 0.14f * (voice_lp1_ - voice_lp2_);
            const float low_s = voice_lp2_;
            const float high_s = am_lp2_ - low_s;
            voice_low_acc_ += (low_s < 0.0f) ? -low_s : low_s;
            voice_high_acc_ += (high_s < 0.0f) ? -high_s : high_s;

            const bool is_pos = (am_lp2_ >= 0.0f);
            if (is_pos != prev_audio_pos_) {
                prev_audio_pos_ = is_pos;
                ++zcr_count_;
            }

            int16_t out = 0;
            if (audio_unmute_) {
                // Soft-limit & scale to comfortable int16 PCM
                float g = am_lp2_ * 16500.0f;
                if (g > 28000.0f) g = 28000.0f + (g - 28000.0f) * 0.15f;
                if (g < -28000.0f) g = -28000.0f + (g + 28000.0f) * 0.15f;
                out = clamp_s16(static_cast<int32_t>(g));
                aud_mag_sum += static_cast<uint32_t>(out < 0 ? -out : out);
            }

            if (i < out_n) {
                dma_buf.p[i].left = out;
                dma_buf.p[i].right = out;
            }
        }

        const float env_avg = env_sum * (1.0f / 32.0f);
        carrier_pwr_smooth_ += 0.12f * (env_avg * env_avg - carrier_pwr_smooth_);

        const int32_t aud_avg = static_cast<int32_t>(aud_mag_sum >> 5);
        audio_smooth_ += (aud_avg - audio_smooth_) >> 2;

        // Publish live AM carrier, voice/whistle metrics & audio VU telemetry at ~31 Hz (48 blocks = 32 ms)
        if (++listen_blocks_ >= 48U) {
            listen_blocks_ = 0U;
            if (auto* ipc = standalone_bb::ipc<AmFftScanIPC>()) {
                ipc->carrier_u8 = power_to_u8(carrier_pwr_smooth_);
                uint32_t apct = static_cast<uint32_t>(audio_smooth_ > 0 ? audio_smooth_ : 0) / 140U;
                if (apct > 100U) apct = 100U;
                ipc->audio_level = audio_unmute_ ? static_cast<uint8_t>(apct) : 0U;
                ipc->listen_clipped = (listen_clip_hits_ >= 12U) ? 1U : 0U;

                // Normalize 1536-sample mean absolute amplitudes to 0..255 (0.5 AM depth ~= 128)
                constexpr float kBandScale = 256.0f / 1536.0f;
                int32_t low_u = static_cast<int32_t>(voice_low_acc_ * kBandScale);
                int32_t high_u = static_cast<int32_t>(voice_high_acc_ * kBandScale);
                if (low_u > 255) low_u = 255;
                if (high_u > 255) high_u = 255;
                ipc->voice_low_u8 = static_cast<uint8_t>(low_u);
                ipc->voice_high_u8 = static_cast<uint8_t>(high_u);

                // Zero-crossing frequency in 10 Hz units: (zcr_count / 2) / 0.032s / 10 = zcr_count * 1.5625
                uint32_t zcr10 = (zcr_count_ * 25U) >> 4;
                if (zcr10 > 255U) zcr10 = 255U;
                ipc->voice_zcr_10hz = static_cast<uint8_t>(zcr10);

                voice_low_acc_ = 0.0f;
                voice_high_acc_ = 0.0f;
                zcr_count_ = 0U;
                listen_clip_hits_ = 0U;

                __DMB();
                ipc->listen_seq = ipc->listen_seq + 1U;
                standalone_bb::signal_host();
            }
        }
    }

    // AM decimation buffers & filters
    std::array<complex16_t, 256> dst_a_{};
    std::array<complex16_t, 32> dst_b_{};
    const buffer_c16_t buf_a_{dst_a_.data(), dst_a_.size()};
    const buffer_c16_t buf_b_{dst_b_.data(), dst_b_.size()};
    dsp::decimate::FIRC8xR16x24FS4Decim8 decim8_0_{};
    dsp::decimate::FIRC16xR16x32Decim8 decim8_1_{};

    // FFT tables & scratch buffers
    float hann_c8_[kN]{};
    float tw_re_[kN / 2U]{};
    float tw_im_[kN / 2U]{};
    uint8_t bitrev_[kN]{};
    float fft_re_[kN]{};
    float fft_im_[kN]{};
    float fft_pwr_acc_[kN]{};

    // Control state
    uint32_t last_cmd_seq_{0};
    volatile bool cmd_pending_{false};
    volatile uint8_t pending_mode_{AmFftScanIPC::kModeScan};
    volatile uint8_t pending_hop_tag_{0};
    volatile bool audio_unmute_{false};

    uint8_t active_mode_{AmFftScanIPC::kModeScan};
    uint8_t active_hop_tag_{0};

    // Scan capture state
    uint32_t scan_settle_left_{kSettleBlocks};
    uint32_t scan_fft_blocks_{0};
    uint32_t scan_idle_cnt_{0};
    uint32_t scan_clip_hits_{0};
    bool scan_published_{false};

    // AM demod & telemetry state
    uint32_t listen_settle_{0};
    uint32_t listen_blocks_{0};
    uint32_t listen_clip_hits_{0};
    float am_carrier_avg_{0.002f};
    float am_hp_x1_{0.0f};
    float am_hp_y1_{0.0f};
    float am_lp1_{0.0f};
    float am_lp2_{0.0f};
    float voice_lp1_{0.0f};
    float voice_lp2_{0.0f};
    float voice_low_acc_{0.0f};
    float voice_high_acc_{0.0f};
    uint32_t zcr_count_{0};
    bool prev_audio_pos_{false};
    float carrier_pwr_smooth_{0.0f};
    int32_t audio_smooth_{0};
};

}  // namespace

int main() {
    audio::dma::init_audio_out();

    static AmFftScanProcessor processor;
    standalone_bb::run(
        processor,
        baseband::Direction::Receive,
        AmFftScanIPC::kSampleRateHz,
        true);

    audio::dma::disable();
    return 0;
}
