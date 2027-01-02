// SPDX-License-Identifier: GPL-2.0-or-later
// Cortex-M4 real-time persistence / digital phosphor FFT engine.
// Executes thousands of 256-point Hann-windowed FFTs per second using the M4F FPU
// and groups them into 8 peak-detected sub-slices per ~45 ms display frame so brief
// FHSS hops (drones, Bluetooth, LoRa, Wi-Fi bursts) stand out cleanly against noise.

#include "phosphor_spec_ipc.hpp"
#include "standalone_baseband.hpp"

#include "dsp_decimate.hpp"
#include "dsp_fir_taps.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr size_t kN = PhosphorSpecIPC::kFftBins;  // 256
constexpr float kPi = 3.14159265358979323846f;

// Fast IEEE-754 log2f (~0.08 dB accuracy, zero libc calls)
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
    // Map [-82 dBFS .. -2 dBFS] -> [0 .. 255] (80 dB total dynamic range, ~0.31 dB/step)
    const float db = 3.0103f * fast_log2f(p2 + 1.0e-10f);
    int32_t v = static_cast<int32_t>((db + 82.0f) * 3.1875f);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return static_cast<uint8_t>(v);
}

class PhosphorSpecProcessor : public standalone_bb::Processor {
   public:
    PhosphorSpecProcessor() {
        init_fft_tables();
        configure_span(PhosphorSpecIPC::kSpan20M);

        if (auto* ipc = standalone_bb::ipc<PhosphorSpecIPC>()) {
            last_config_seq_ = ipc->config_seq;
            configure_span(ipc->span_index);
        }
    }

    void on_signal() override {
        auto* ipc = standalone_bb::ipc<PhosphorSpecIPC>();
        if (!ipc) return;

        if (ipc->config_seq != last_config_seq_) {
            last_config_seq_ = ipc->config_seq;
            pending_span_ = ipc->span_index;
            reconfig_pending_ = true;
        }
    }

    void execute(const buffer_c8_t& buffer) override {
        if (reconfig_pending_) {
            reconfig_pending_ = false;
            configure_span(pending_span_);
        }

        // Fast raw ADC saturation check
        for (size_t i = 0; i < buffer.count; i += 32U) {
            const int8_t re = buffer.p[i].real();
            const int8_t im = buffer.p[i].imag();
            if (re >= 124 || re <= -124 || im >= 124 || im <= -124) {
                ++clip_hits_;
            }
        }

        if (current_span_ == PhosphorSpecIPC::kSpan1M) {
            const auto ch = decim4_.execute(buffer, dec_buf_);
            // 512 complex16 samples -> 2 gapless 256-pt FFTs
            if (ch.count >= kN) {
                run_fft_c16(ch.p);
                if (ch.count >= 2U * kN) {
                    run_fft_c16(ch.p + kN);
                }
            }
        } else if (current_span_ == PhosphorSpecIPC::kSpan500k) {
            const auto ch = decim8_.execute(buffer, dec_buf_);
            // 256 complex16 samples -> 1 gapless 256-pt FFT
            if (ch.count >= kN) {
                run_fft_c16(ch.p);
            }
        } else {
            // Direct Zero-IF spans: 20M, 10M, 5M, 2.5M (2048 complex8 samples/block)
            if (current_span_ == PhosphorSpecIPC::kSpan20M) {
                // 1 FFT every 2nd block (~4,880 FFTs/s, safe CPU margin with 0 DMA drops)
                if ((block_in_slice_ & 1U) == 0U && buffer.count >= kN) {
                    const size_t off = (rot_offset_ & 7U) * kN;
                    ++rot_offset_;
                    run_fft_c8(buffer.p + off);
                }
            } else if (current_span_ == PhosphorSpecIPC::kSpan10M) {
                // 1 FFT every block (~4,880 FFTs/s)
                if (buffer.count >= kN) {
                    const size_t off = (rot_offset_ & 7U) * kN;
                    ++rot_offset_;
                    run_fft_c8(buffer.p + off);
                }
            } else if (current_span_ == PhosphorSpecIPC::kSpan5M) {
                // 2 evenly spaced FFTs per block (~4,880 FFTs/s)
                if (buffer.count >= 1024U + kN) {
                    run_fft_c8(buffer.p);
                    run_fft_c8(buffer.p + 1024U);
                }
            } else {
                // 2.5M: 4 evenly spaced FFTs per block (~4,880 FFTs/s)
                if (buffer.count >= 1536U + kN) {
                    run_fft_c8(buffer.p);
                    run_fft_c8(buffer.p + 512U);
                    run_fft_c8(buffer.p + 1024U);
                    run_fft_c8(buffer.p + 1536U);
                }
            }
        }

        if (++block_in_slice_ >= blocks_per_slice_) {
            block_in_slice_ = 0U;
            finish_slice();
        }
    }

   private:
    void init_fft_tables() {
        for (size_t i = 0; i < kN; ++i) {
            const float w = 0.5f * (1.0f - cosf((2.0f * kPi * static_cast<float>(i)) / static_cast<float>(kN - 1U)));
            hann_c8_[i] = w * (1.0f / (128.0f * 128.0f));
            hann_c16_[i] = w * (1.0f / (32768.0f * 128.0f));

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

    void configure_span(uint8_t span) {
        using Shift4 = dsp::decimate::FIRC8xR16x24FS4Decim4::Shift;
        using Shift8 = dsp::decimate::FIRC8xR16x24FS4Decim8::Shift;

        if (span > PhosphorSpecIPC::kSpan500k) {
            span = PhosphorSpecIPC::kSpan20M;
        }
        current_span_ = span;
        zero_if_dc_notch_ = (span <= PhosphorSpecIPC::kSpan2M5);

        // Choose blocks_per_slice_ so 8 slices ~= 45 ms (~22 FPS) at every span
        switch (span) {
            case PhosphorSpecIPC::kSpan20M:
                blocks_per_slice_ = 55U;  // 440 * 102.4us = 45.1ms
                nominal_ffts_per_sec_ = 4883U;
                break;
            case PhosphorSpecIPC::kSpan10M:
                blocks_per_slice_ = 28U;  // 224 * 204.8us = 45.9ms
                nominal_ffts_per_sec_ = 4883U;
                break;
            case PhosphorSpecIPC::kSpan5M:
                blocks_per_slice_ = 14U;  // 112 * 409.6us = 45.9ms
                nominal_ffts_per_sec_ = 4883U;
                break;
            case PhosphorSpecIPC::kSpan2M5:
                blocks_per_slice_ = 7U;   // 56 * 819.2us = 45.9ms
                nominal_ffts_per_sec_ = 4883U;
                break;
            case PhosphorSpecIPC::kSpan1M:
                decim4_.configure(taps_200k_wfm_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift4::Down);
                blocks_per_slice_ = 11U;  // 88 * 512us = 45.1ms (4 MHz ADC)
                nominal_ffts_per_sec_ = 3906U;
                break;
            case PhosphorSpecIPC::kSpan500k:
            default:
                decim8_.configure(taps_25k0_tetra_decim_0.taps, dsp::decimate::c8_to_c32_sat_scalar, Shift8::Down);
                blocks_per_slice_ = 11U;  // 88 * 512us = 45.1ms (4 MHz ADC)
                nominal_ffts_per_sec_ = 1953U;
                break;
        }

        block_in_slice_ = 0U;
        slice_idx_ = 0U;
        clip_hits_ = 0U;
        std::memset(slice_peak_, 0, sizeof(slice_peak_));
    }

    void execute_fft_and_accumulate() {
        // In-place Radix-2 DIT FFT on fft_re_ / fft_im_ (already bit-reversed at load)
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

        // Convert to FFT-shifted 0..255 dB scale and update sub-window max-hold
        for (size_t x = 0; x < kN; ++x) {
            const size_t bin = (x + (kN / 2U)) & (kN - 1U);
            const float r = fft_re_[bin];
            const float im = fft_im_[bin];
            const uint8_t v = power_to_u8(r * r + im * im);
            if (v > slice_peak_[x]) {
                slice_peak_[x] = v;
            }
        }
    }

    void run_fft_c8(const complex8_t* src) {
        for (size_t i = 0; i < kN; ++i) {
            const uint8_t dst = bitrev_[i];
            const float w = hann_c8_[i];
            fft_re_[dst] = static_cast<float>(src[i].real()) * w;
            fft_im_[dst] = static_cast<float>(src[i].imag()) * w;
        }
        execute_fft_and_accumulate();
    }

    void run_fft_c16(const complex16_t* src) {
        for (size_t i = 0; i < kN; ++i) {
            const uint8_t dst = bitrev_[i];
            const float w = hann_c16_[i];
            fft_re_[dst] = static_cast<float>(src[i].real()) * w;
            fft_im_[dst] = static_cast<float>(src[i].imag()) * w;
        }
        execute_fft_and_accumulate();
    }

    void finish_slice() {
        auto* ipc = standalone_bb::ipc<PhosphorSpecIPC>();
        if (!ipc) {
            std::memset(slice_peak_, 0, sizeof(slice_peak_));
            return;
        }

        // Suppress Zero-IF hardware DC spike at exact center bin (128)
        if (zero_if_dc_notch_) {
            slice_peak_[128] = static_cast<uint8_t>((static_cast<uint16_t>(slice_peak_[127]) + slice_peak_[129]) >> 1);
            slice_peak_[127] = static_cast<uint8_t>((static_cast<uint16_t>(slice_peak_[126]) + slice_peak_[128]) >> 1);
            slice_peak_[129] = static_cast<uint8_t>((static_cast<uint16_t>(slice_peak_[128]) + slice_peak_[130]) >> 1);
        }

        const uint8_t write_buf = static_cast<uint8_t>(1U - ipc->ready_buf);
        std::memcpy(ipc->slices[write_buf][slice_idx_], slice_peak_, kN);
        std::memset(slice_peak_, 0, sizeof(slice_peak_));

        if (++slice_idx_ >= PhosphorSpecIPC::kSlicesPerFrame) {
            slice_idx_ = 0U;

            // Compute frame noise floor estimate (25th-percentile-ish average) & strongest peak bin
            uint32_t low_sum = 0U;
            uint32_t low_cnt = 0U;
            uint8_t max_v = 0U;
            uint8_t max_b = 128U;

            // Use first slice for quick floor estimate and all slices for peak bin
            for (size_t x = 4; x < kN - 4; ++x) {
                uint8_t bin_max = 0U;
                uint16_t bin_sum = 0U;
                for (size_t s = 0; s < PhosphorSpecIPC::kSlicesPerFrame; ++s) {
                    const uint8_t v = ipc->slices[write_buf][s][x];
                    bin_sum += v;
                    if (v > bin_max) bin_max = v;
                }
                const uint8_t avg_v = static_cast<uint8_t>(bin_sum >> 3);
                if (x >= 16 && x < kN - 16) {
                    low_sum += avg_v;
                    ++low_cnt;
                }
                if (bin_max > max_v) {
                    max_v = bin_max;
                    max_b = static_cast<uint8_t>(x);
                }
            }

            const uint8_t floor_est = (low_cnt > 0U) ? static_cast<uint8_t>(low_sum / low_cnt) : 40U;
            floor_smooth_ += (static_cast<int32_t>(floor_est) - floor_smooth_) >> 2;

            ipc->noise_floor_u8 = static_cast<uint8_t>(floor_smooth_ < 0 ? 0 : (floor_smooth_ > 255 ? 255 : floor_smooth_));
            ipc->peak_bin = max_b;
            ipc->peak_val_u8 = max_v;
            ipc->ffts_per_sec = nominal_ffts_per_sec_;
            ipc->clipped = (clip_hits_ >= 12U) ? 1U : 0U;
            clip_hits_ = 0U;

            __DMB();
            ipc->ready_buf = write_buf;
            ipc->frame_seq = ipc->frame_seq + 1U;
            standalone_bb::signal_host();
        }
    }

    // Decimation buffers (only used for 1M and 500k spans)
    std::array<complex16_t, 512> dec_storage_{};
    const buffer_c16_t dec_buf_{dec_storage_.data(), dec_storage_.size()};
    dsp::decimate::FIRC8xR16x24FS4Decim4 decim4_{};
    dsp::decimate::FIRC8xR16x24FS4Decim8 decim8_{};

    // FFT tables & scratch buffers
    float hann_c8_[kN]{};
    float hann_c16_[kN]{};
    float tw_re_[kN / 2U]{};
    float tw_im_[kN / 2U]{};
    uint8_t bitrev_[kN]{};
    float fft_re_[kN]{};
    float fft_im_[kN]{};
    uint8_t slice_peak_[kN]{};

    uint32_t last_config_seq_{0};
    volatile bool reconfig_pending_{false};
    volatile uint8_t pending_span_{PhosphorSpecIPC::kSpan20M};

    uint8_t current_span_{PhosphorSpecIPC::kSpan20M};
    bool zero_if_dc_notch_{true};
    uint32_t blocks_per_slice_{55U};
    uint32_t nominal_ffts_per_sec_{4883U};
    uint32_t block_in_slice_{0};
    uint32_t slice_idx_{0};
    uint32_t rot_offset_{0};
    uint32_t clip_hits_{0};
    int32_t floor_smooth_{48};
};

}  // namespace

int main() {
    static PhosphorSpecProcessor processor;
    standalone_bb::run(
        processor,
        baseband::Direction::Receive,
        20'000'000U,
        true);
    return 0;
}
