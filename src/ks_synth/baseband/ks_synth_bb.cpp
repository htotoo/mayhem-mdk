// SPDX-License-Identifier: GPL-2.0-or-later
// Cortex-M4 8-voice fixed-point Karplus-Strong plucked-string synthesizer.
// Streams 24 kHz stereo PCM directly to PortaPack's I2S0 GPDMA audio ring
// with allpass fractional-delay tuning, pluck-position comb filtering,
// 6 acoustic instrument voicings, and live per-string amplitude telemetry.

#include "ks_synth_ipc.hpp"
#include "standalone_baseband.hpp"

#include "audio_dma.hpp"
#include "gpdma.hpp"
#include "portapack_dma.hpp"

#include "ch.h"

#include <cstdint>
#include <cstring>

using namespace lpc43xx;

namespace {

constexpr auto& i2s0_tx_dma = gpdma::channels[portapack::i2s0_tx_gpdma_channel_number];
constexpr size_t kDmaFrames = 32U;
constexpr size_t kMaxDelay = 600U;  // Down to 40 Hz at 24 kHz (covers deep bass E1=41.2 Hz)

WORKING_AREA(ks_audio_worker_wa, 2048);
Thread* volatile audio_worker_thread = nullptr;

// Fast 32-bit xorshift PRNG for burst excitation
uint32_t rng_state = 0x9E3779B9U;

inline int16_t next_noise_q15() {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return static_cast<int16_t>(x >> 16);
}

inline int16_t clamp_s16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<int16_t>(v);
}

// Soft saturator so strumming all 8 voices hard never produces harsh digital clipping
inline int16_t soft_clip(int32_t x) {
    if (x > 26000) {
        const int32_t d = x - 26000;
        x = 26000 + ((d * 6500) / (d + 6500));
    } else if (x < -26000) {
        const int32_t d = -x - 26000;
        x = -26000 - ((d * 6500) / (d + 6500));
    }
    return clamp_s16(x);
}

struct InstrumentParams {
    int32_t decay_q15;      // Loop damping factor (Q15, e.g. 32640 = 0.9961)
    int32_t bright_q15;     // 2-tap averaging weight (16384 = 50/50 warm, 26000 = bright)
    int32_t pick_lp_q15;    // Excitation low-pass smoothing (lower = mellower finger pluck)
    bool sitar_buzz;        // Subtle jawari bridge nonlinearity
    bool octave_down;       // Bass preset drops pitch by 1 octave
};

InstrumentParams get_instrument_params(uint8_t inst, uint8_t decay_mode) {
    InstrumentParams p{};
    switch (inst) {
        case KsSynthIPC::kInstHarp:
            p = {32680, 19500, 14000, false, false};  // Long lush sustain, gentle attack
            break;
        case KsSynthIPC::kInstKoto:
            p = {32520, 26500, 28000, false, false};  // Bright crisp pluck, medium-fast tail
            break;
        case KsSynthIPC::kInstBass:
            p = {32620, 15000, 10000, false, true};   // Deep octave-down warm bass
            break;
        case KsSynthIPC::kInstSitar:
            p = {32670, 25000, 24000, true, false};   // Shimmering metallic jawari resonance
            break;
        case KsSynthIPC::kInstBanjo:
            p = {32380, 28000, 30000, false, false};  // Snappy twangy short decay
            break;
        case KsSynthIPC::kInstGuitar:
        default:
            p = {32610, 20000, 20000, false, false};  // Balanced acoustic guitar
            break;
    }

    // Apply user Decay adjustment (0=Short, 1=Medium, 2=Long)
    if (decay_mode == 0U) {
        p.decay_q15 -= 240;
    } else if (decay_mode == 2U) {
        p.decay_q15 += 55;
        if (p.decay_q15 > 32740) p.decay_q15 = 32740;
    }
    return p;
}

class KarplusStrongVoice {
   public:
    void reset() {
        memset(ring_, 0, sizeof(ring_));
        len_ = 100;
        idx_ = 0;
        prev_sample_ = 0;
        ap_x1_ = 0;
        ap_y1_ = 0;
        ap_c_q15_ = 0;
        env_peak_ = 0;
        active_ = false;
        muting_ = false;
    }

    void palm_mute() {
        if (active_) {
            muting_ = true;
        }
    }

    void pluck(uint16_t freq_x10, uint8_t velocity, uint8_t pluck_pos, const InstrumentParams& params) {
        float freq_hz = static_cast<float>(freq_x10) * 0.1f;
        if (params.octave_down) {
            freq_hz *= 0.5f;
        }
        if (freq_hz < 42.0f) freq_hz = 42.0f;
        if (freq_hz > 2000.0f) freq_hz = 2000.0f;

        // Account for 0.5-sample group delay of the 2-tap averaging filter
        const float exact_delay = (static_cast<float>(KsSynthIPC::kAudioSampleRate) / freq_hz) - 0.5f;
        int32_t n = static_cast<int32_t>(exact_delay);
        float frac = exact_delay - static_cast<float>(n);
        if (frac < 0.25f && n > 12) {
            n -= 1;
            frac += 1.0f;
        }
        if (n < 12) n = 12;
        if (n >= static_cast<int32_t>(kMaxDelay)) n = static_cast<int32_t>(kMaxDelay - 1);

        // First-order allpass coefficient c = (1 - frac) / (1 + frac) in Q15
        const float c = (1.0f - frac) / (1.0f + frac);
        ap_c_q15_ = static_cast<int32_t>(c * 32768.0f);

        len_ = static_cast<uint16_t>(n);
        idx_ = 0;
        prev_sample_ = 0;
        ap_x1_ = 0;
        ap_y1_ = 0;
        muting_ = false;
        decay_q15_ = params.decay_q15;
        bright_q15_ = params.bright_q15;
        sitar_buzz_ = params.sitar_buzz;

        // Generate velocity-scaled shaped noise burst into the ring buffer
        const int32_t amp = (static_cast<int32_t>(velocity) * 260);  // up to ~26000
        const int32_t lp_a = params.pick_lp_q15;
        const int32_t lp_b = 32768 - lp_a;
        int32_t lp_state = 0;

        for (uint16_t i = 0; i < len_; ++i) {
            const int32_t raw = (static_cast<int32_t>(next_noise_q15()) * amp) >> 15;
            lp_state = (raw * lp_a + lp_state * lp_b) >> 15;
            ring_[i] = clamp_s16(lp_state);
        }

        // Pluck-position comb filter: simulates plucking at neck (warm) vs bridge (bright)
        uint16_t comb_d = static_cast<uint16_t>((static_cast<uint32_t>(len_) * pluck_pos) / 200U);
        if (comb_d < 2U) comb_d = 2U;
        if (comb_d >= len_) comb_d = len_ - 1U;
        for (int32_t i = static_cast<int32_t>(len_) - 1; i >= static_cast<int32_t>(comb_d); --i) {
            const int32_t shaped = (static_cast<int32_t>(ring_[i]) - static_cast<int32_t>(ring_[i - comb_d])) * 3 / 4;
            ring_[i] = clamp_s16(shaped);
        }

        // Remove DC offset after comb shaping so the waveguide oscillates and decays cleanly to zero
        int32_t dc_sum = 0;
        for (uint16_t i = 0; i < len_; ++i) {
            dc_sum += ring_[i];
        }
        const int32_t dc_mean = dc_sum / static_cast<int32_t>(len_);
        for (uint16_t i = 0; i < len_; ++i) {
            ring_[i] = clamp_s16(static_cast<int32_t>(ring_[i]) - dc_mean);
        }

        env_peak_ = static_cast<int32_t>(velocity) * 200;
        active_ = true;
    }

    inline int32_t step() {
        if (!active_) return 0;

        const int32_t cur = ring_[idx_];

        // Core Karplus-Strong 2-tap weighted averaging low-pass + loop decay.
        // Truncate toward zero (not arithmetic >>) so negative values never stick in a DC limit cycle.
        const int32_t avg_num = cur * bright_q15_ + prev_sample_ * (32768 - bright_q15_);
        const int32_t avg = (avg_num >= 0) ? (avg_num >> 15) : -((-avg_num) >> 15);
        prev_sample_ = cur;

        const int32_t eff_decay = muting_ ? 30200 : decay_q15_;
        const int32_t decay_num = avg * eff_decay;
        const int32_t damped = (decay_num >= 0) ? (decay_num >> 15) : -((-decay_num) >> 15);

        // First-order allpass fractional-delay filter for exact musical tuning
        const int32_t ap_num = ap_c_q15_ * (damped - ap_y1_);
        int32_t ap_out = ((ap_num >= 0) ? (ap_num >> 15) : -((-ap_num) >> 15)) + ap_x1_;
        ap_x1_ = damped;
        ap_y1_ = ap_out;

        // Optional sitar jawari harmonic shimmer
        if (sitar_buzz_) {
            const int32_t abs_v = (ap_out < 0) ? -ap_out : ap_out;
            if (abs_v > 6500) {
                ap_out += ((ap_out > 0) ? -320 : 320);
            }
        }

        ring_[idx_] = clamp_s16(ap_out);
        if (++idx_ >= len_) {
            idx_ = 0;
        }

        const int32_t mag = (cur < 0) ? -cur : cur;
        if (mag > env_peak_) {
            env_peak_ = mag;
        } else {
            env_peak_ -= (env_peak_ >> 10) + 1;
            if (env_peak_ < 0) env_peak_ = 0;
        }

        if (env_peak_ < 120) {
            active_ = false;
            muting_ = false;
            env_peak_ = 0;
        }

        return cur;
    }

    bool active() const { return active_; }
    uint8_t env_pct() const {
        if (!active_) return 0U;
        uint32_t pct = static_cast<uint32_t>(env_peak_) / 180U;
        return static_cast<uint8_t>(pct > 100U ? 100U : pct);
    }

   private:
    int16_t ring_[kMaxDelay];
    uint16_t len_;
    uint16_t idx_;
    int32_t prev_sample_;
    int32_t ap_x1_;
    int32_t ap_y1_;
    int32_t ap_c_q15_;
    int32_t decay_q15_;
    int32_t bright_q15_;
    int32_t env_peak_;
    bool sitar_buzz_;
    bool active_;
    bool muting_;
};

// 8 polyphonic voices (only 8 * 1240 B = ~9.9 KiB total M4 RAM!)
KarplusStrongVoice voices[KsSynthIPC::kNumStrings];

// Stereo pan weights (Q8: 0..256) gently spreading bass (left) to treble (right)
constexpr uint16_t kPanLeft[KsSynthIPC::kNumStrings] = {196, 180, 164, 148, 128, 108, 92, 76};
constexpr uint16_t kPanRight[KsSynthIPC::kNumStrings] = {76, 92, 108, 128, 148, 164, 180, 196};

msg_t audio_worker_fn(void*) {
    for (auto& v : voices) {
        v.reset();
    }

    // Wait for standalone_bb::run() (in main) to announce STANDALONE_BB_READY first.
    while (!chThdShouldTerminate() && !standalone_bb::should_stop()) {
        auto* b = standalone_bb::bridge();
        if (b && b->status == STANDALONE_BB_READY) {
            break;
        }
        chThdSleepMilliseconds(1);
    }

    uint32_t last_mute_seq = 0;
    uint32_t block_cnt = 0;
    int32_t vu_smooth = 0;
    const gpdma::channel::LLI* last_lli = i2s0_tx_dma.next_lli();

    while (!chThdShouldTerminate() && !standalone_bb::should_stop()) {
        // 1. Drain any pending pluck / mute commands from M0
        if (auto* ipc = standalone_bb::ipc<KsSynthIPC>()) {
            const uint32_t mseq = ipc->mute_seq;
            if (mseq != last_mute_seq) {
                last_mute_seq = mseq;
                for (auto& v : voices) {
                    v.palm_mute();
                }
            }

            const InstrumentParams params = get_instrument_params(ipc->instrument, ipc->decay_mode);
            while (ipc->queue_tail != ipc->queue_head) {
                const uint32_t slot = ipc->queue_tail & (KsSynthIPC::kQueueSize - 1U);
                const KsPluckEvent ev = ipc->queue[slot];
                __DMB();
                ipc->queue_tail = ipc->queue_tail + 1U;

                if (ev.voice < KsSynthIPC::kNumStrings) {
                    voices[ev.voice].pluck(ev.freq_x10, ev.velocity, ev.pluck_pos, params);
                }
            }
        }

        // 2. Pace to hardware I2S0 TX GPDMA (32 stereo frames = 1.333 ms at 24 kHz)
        const systime_t t0 = chTimeNow();
        bool dma_ticked = false;
        while (i2s0_tx_dma.next_lli() == last_lli) {
            if (standalone_bb::should_stop() || chThdShouldTerminate()) {
                return 0;
            }
            if ((chTimeNow() - t0) > MS2ST(20)) {
                break;
            }
            __WFI();
        }
        const auto* cur_lli = i2s0_tx_dma.next_lli();
        dma_ticked = (cur_lli != last_lli);
        last_lli = cur_lli;

        auto dma_buf = audio::dma::tx_empty_buffer();
        if (!dma_ticked || !dma_buf.p || dma_buf.count == 0) {
            chThdSleepMilliseconds(2);
            continue;
        }

        // 3. Synthesize 32 stereo frames across all 8 Karplus-Strong voices
        const size_t n = (dma_buf.count < kDmaFrames) ? dma_buf.count : kDmaFrames;
        uint32_t mag_sum = 0;

        for (size_t i = 0; i < n; ++i) {
            int32_t sum_l = 0;
            int32_t sum_r = 0;

            for (size_t s = 0; s < KsSynthIPC::kNumStrings; ++s) {
                if (voices[s].active()) {
                    const int32_t sample = voices[s].step();
                    sum_l += (sample * static_cast<int32_t>(kPanLeft[s])) >> 8;
                    sum_r += (sample * static_cast<int32_t>(kPanRight[s])) >> 8;
                }
            }

            // Boost gently and soft-clip
            const int16_t out_l = soft_clip((sum_l * 5) >> 2);
            const int16_t out_r = soft_clip((sum_r * 5) >> 2);
            dma_buf.p[i].left = out_l;
            dma_buf.p[i].right = out_r;

            const int32_t mono = (out_l + out_r) >> 1;
            mag_sum += static_cast<uint32_t>(mono < 0 ? -mono : mono);
        }

        const int32_t avg = static_cast<int32_t>(mag_sum >> 5);
        vu_smooth += (avg - vu_smooth) >> 2;

        // 4. Push live string vibration + master VU telemetry at ~30 Hz (every 24 blocks)
        if ((++block_cnt & 23U) == 0U) {
            if (auto* ipc = standalone_bb::ipc<KsSynthIPC>()) {
                uint16_t act = 0;
                for (size_t s = 0; s < KsSynthIPC::kNumStrings; ++s) {
                    const uint8_t ep = voices[s].env_pct();
                    ipc->string_env[s] = ep;
                    if (ep > 0U) ++act;
                }
                uint32_t pct = 0U;
                if (act == 0U) {
                    vu_smooth = 0;
                } else {
                    pct = static_cast<uint32_t>(vu_smooth > 0 ? vu_smooth : 0) / 140U;
                    if (pct > 100U) pct = 100U;
                }
                ipc->audio_level = static_cast<uint16_t>(pct);
                ipc->active_voices = act;
            }
        }
    }

    return 0;
}

class KsSynthProcessor : public standalone_bb::Processor {
   public:
    void on_signal() override {
        // Commands are polled directly from the 1.33 ms audio loop; nothing extra needed here.
    }
};

}  // namespace

int main() {
    audio::dma::init_audio_out();

    audio_worker_thread = chThdCreateStatic(
        ks_audio_worker_wa,
        sizeof(ks_audio_worker_wa),
        NORMALPRIO - 1,
        audio_worker_fn,
        nullptr);

    static KsSynthProcessor processor;
    standalone_bb::run(processor, baseband::Direction::Receive, 0, false);

    if (audio_worker_thread) {
        chThdTerminate(audio_worker_thread);
        chThdWait(audio_worker_thread);
        audio_worker_thread = nullptr;
    }

    audio::dma::disable();
    return 0;
}
