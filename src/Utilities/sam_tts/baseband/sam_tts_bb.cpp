// SPDX-License-Identifier: GPL-2.0-or-later
// Cortex-M4 standalone real-time SAM (Software Automatic Mouth) TTS baseband.
// Streams 22,050 Hz SAM formant synthesis directly to PortaPack's 24 kHz I2S
// audio GPDMA ring buffer with zero WAV files and zero heap allocation.

#include "sam_tts_ipc.hpp"
#include "standalone_baseband.hpp"

#include "audio_dma.hpp"
#include "gpdma.hpp"
#include "portapack_dma.hpp"

#include "reciter.h"
#include "render.h"
#include "sam.h"

#include "ch.h"

#include <cstdint>
#include <cstring>

using namespace lpc43xx;

namespace {

constexpr eventmask_t EVT_WAKE_TTS = EVENT_MASK(0);
constexpr auto& i2s0_tx_dma = gpdma::channels[portapack::i2s0_tx_gpdma_channel_number];

// Fixed-point 16.16 step for 22,050 Hz -> 24,000 Hz linear resampling
constexpr uint32_t kResampleStep = (SamTtsIPC::kSamSampleRate << 16) / SamTtsIPC::kAudioSampleRate;  // 60211
constexpr size_t kDmaFrames = 32;

WORKING_AREA(sam_tts_worker_wa, 3072);
Thread* volatile tts_worker_thread = nullptr;

volatile uint32_t active_speak_seq = 0;
volatile uint32_t active_stop_seq = 0;
volatile bool abort_flag = false;

// Streaming resampler & DMA pacer state (only touched by tts_worker_thread)
const gpdma::channel::LLI* last_lli = nullptr;
int16_t out_block[kDmaFrames];
size_t out_idx = 0;
int32_t prev_sam_s = 0;
uint32_t resample_phase = 0;
uint32_t fade_in_samples = 0;
uint32_t total_samples = 0;
uint32_t vu_block_cnt = 0;
int32_t vu_smooth = 0;

bool wait_and_write_dma_block(const int16_t* mono32) {
    // Wait for I2S TX GPDMA to advance to the next 32-frame LLI (1.333 ms at 24 kHz).
    const systime_t start_tick = chTimeNow();
    while (i2s0_tx_dma.next_lli() == last_lli) {
        if (standalone_bb::should_stop()) {
            abort_flag = true;
            return false;
        }
        // Fallback timeout (~50 ms) prevents hanging if M0 hasn't started I2S clock yet.
        if ((chTimeNow() - start_tick) > MS2ST(50)) {
            break;
        }
        __WFI();
    }
    last_lli = i2s0_tx_dma.next_lli();

    auto dma_buf = audio::dma::tx_empty_buffer();
    if (!dma_buf.p || dma_buf.count == 0) {
        return true;
    }

    const size_t n = (dma_buf.count < kDmaFrames) ? dma_buf.count : kDmaFrames;
    uint32_t mag_sum = 0;
    for (size_t i = 0; i < n; ++i) {
        const int16_t s = mono32[i];
        dma_buf.p[i].left = s;
        dma_buf.p[i].right = s;
        mag_sum += static_cast<uint32_t>(s < 0 ? -s : s);
    }

    total_samples += static_cast<uint32_t>(n);
    const int32_t avg = static_cast<int32_t>(mag_sum >> 5);
    vu_smooth += (avg - vu_smooth) >> 2;

    if ((++vu_block_cnt & 15U) == 0U) {
        if (auto* ipc = standalone_bb::ipc<SamTtsIPC>()) {
            uint32_t pct = static_cast<uint32_t>(vu_smooth > 0 ? vu_smooth : 0) / 140U;
            if (pct > 100U) pct = 100U;
            ipc->audio_level = static_cast<uint16_t>(pct);
            ipc->samples_played = total_samples;
            standalone_bb::signal_host();
        }
    }
    return true;
}

void push_pcm_24k(int16_t s) {
    // Gentle 32-sample fade-in at start of utterance to prevent speaker click
    if (fade_in_samples < 32U) {
        s = static_cast<int16_t>((static_cast<int32_t>(s) * static_cast<int32_t>(fade_in_samples)) >> 5);
        ++fade_in_samples;
    }
    out_block[out_idx++] = s;
    if (out_idx >= kDmaFrames) {
        out_idx = 0;
        wait_and_write_dma_block(out_block);
    }
}

void flush_silence_ring() {
    // Smooth fade-out of any partial block followed by 8 silent blocks to zero the entire DMA ring.
    if (out_idx > 0) {
        while (out_idx < kDmaFrames) {
            out_block[out_idx++] = 0;
        }
        out_idx = 0;
        wait_and_write_dma_block(out_block);
    }

    int16_t zeros[kDmaFrames]{};
    for (size_t b = 0; b < 8; ++b) {
        if (standalone_bb::should_stop()) break;
        wait_and_write_dma_block(zeros);
    }
}

void sanitize_to_sam_text(const char* src, unsigned char* dst, size_t dst_cap) {
    memset(dst, 0, dst_cap);
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0' && j + 4 < dst_cap; ++i) {
        unsigned char c = static_cast<unsigned char>(src[i]);
        if (c >= 'a' && c <= 'z') {
            c = static_cast<unsigned char>(c - 'a' + 'A');
        }
        // Keep printable ASCII that SAM reciter understands; map others to space
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == ' ' || c == '.' || c == ',' || c == '?' || c == '!' ||
            c == '-' || c == '\'') {
            dst[j++] = c;
        } else {
            dst[j++] = ' ';
        }
    }
    // Trim trailing spaces
    while (j > 0 && dst[j - 1] == ' ') --j;
    dst[j++] = '[';  // SAM reciter end-of-text marker
    dst[j] = '\0';
}

msg_t tts_worker_fn(void*) {
    // Wait for standalone_bb::run() (in main) to announce STANDALONE_BB_READY first.
    while (!chThdShouldTerminate() && !standalone_bb::should_stop()) {
        auto* b = standalone_bb::bridge();
        if (b && b->status == STANDALONE_BB_READY) {
            break;
        }
        chThdSleepMilliseconds(1);
    }

    while (!chThdShouldTerminate() && !standalone_bb::should_stop()) {
        chEvtWaitAnyTimeout(EVT_WAKE_TTS, MS2ST(50));
        if (chThdShouldTerminate() || standalone_bb::should_stop()) {
            break;
        }

        auto* ipc = standalone_bb::ipc<SamTtsIPC>();
        if (!ipc) continue;

        if (ipc->stop_seq != active_stop_seq) {
            active_stop_seq = ipc->stop_seq;
        }

        if (ipc->speak_seq == active_speak_seq) {
            continue;
        }

        // Latch command snapshot before synthesizing
        const uint32_t req_seq = ipc->speak_seq;
        active_speak_seq = req_seq;
        active_stop_seq = ipc->stop_seq;
        abort_flag = false;

        char local_text[SamTtsIPC::kMaxTextLen];
        memcpy(local_text, ipc->text, sizeof(local_text));
        local_text[sizeof(local_text) - 1] = '\0';

        const uint8_t spd = (ipc->speed >= 20 && ipc->speed <= 200) ? ipc->speed : 72;
        const uint8_t pit = (ipc->pitch >= 20 && ipc->pitch <= 200) ? ipc->pitch : 64;
        const uint8_t mth = (ipc->mouth >= 30 && ipc->mouth <= 240) ? ipc->mouth : 128;
        const uint8_t thr = (ipc->throat >= 30 && ipc->throat <= 240) ? ipc->throat : 128;
        const int sing = ipc->singmode ? 1 : 0;

        unsigned char sam_buf[256];
        sanitize_to_sam_text(local_text, sam_buf, sizeof(sam_buf));

        ipc->state = SamTtsIPC::kStateSpeaking;
        ipc->ack_seq = req_seq;
        ipc->audio_level = 0;
        ipc->samples_played = 0;
        standalone_bb::signal_host();

        // Reset real-time resampler & resync audio DMA ring cleanly
        audio::dma::shrink_tx_buffer(false);
        out_idx = 0;
        prev_sam_s = 0;
        resample_phase = 0;
        fade_in_samples = 0;
        total_samples = 0;
        vu_block_cnt = 0;
        vu_smooth = 0;
        last_lli = i2s0_tx_dma.next_lli();

        bool ok = false;
        if (sam_buf[0] != '[' && TextToPhonemes(sam_buf) != 0) {
            sam_buf[255] = '\0';
            SetSpeed(spd);
            SetPitch(pit);
            SetMouth(mth);
            SetThroat(thr);
            SetSingmode(sing);
            SetInput(reinterpret_cast<const char*>(sam_buf));
            ok = (SAMMain() != 0);
        }

        flush_silence_ring();

        ipc->audio_level = 0;
        ipc->samples_played = total_samples;
        ipc->state = (ok || abort_flag) ? SamTtsIPC::kStateIdle : SamTtsIPC::kStateError;
        standalone_bb::signal_host();
    }

    flush_silence_ring();
    return 0;
}

class SamTtsProcessor : public standalone_bb::Processor {
   public:
    void on_signal() override {
        auto* ipc = standalone_bb::ipc<SamTtsIPC>();
        if (!ipc) return;

        // Abort currently speaking utterance immediately if a Stop or new Speak arrived
        if (ipc->stop_seq != active_stop_seq || ipc->speak_seq != active_speak_seq) {
            abort_flag = true;
            if (tts_worker_thread) {
                chEvtSignal(tts_worker_thread, EVT_WAKE_TTS);
            }
        }
    }
};

}  // namespace

extern "C" void sam_audio_emit_u8(unsigned char sample) {
    if (abort_flag || standalone_bb::should_stop()) return;

    // Unsigned 8-bit centered at 128 -> signed 16-bit PCM with generous headroom
    const int32_t next_s = (static_cast<int32_t>(sample) - 128) * 180;

    while (resample_phase < 65536U) {
        const int32_t interp = prev_sam_s + (((next_s - prev_sam_s) * static_cast<int32_t>(resample_phase)) >> 16);
        push_pcm_24k(static_cast<int16_t>(interp));
        resample_phase += kResampleStep;
        if (abort_flag) return;
    }
    resample_phase -= 65536U;
    prev_sam_s = next_s;
}

extern "C" int sam_audio_should_abort(void) {
    return (abort_flag || standalone_bb::should_stop()) ? 1 : 0;
}

int main() {
    audio::dma::init_audio_out();

    tts_worker_thread = chThdCreateStatic(
        sam_tts_worker_wa,
        sizeof(sam_tts_worker_wa),
        NORMALPRIO - 1,
        tts_worker_fn,
        nullptr);

    static SamTtsProcessor processor;
    // enable_sgpio_dma = false: pure real-time audio synthesizer, no RF/SGPIO needed.
    standalone_bb::run(processor, baseband::Direction::Receive, 0, false);

    abort_flag = true;
    if (tts_worker_thread) {
        chThdTerminate(tts_worker_thread);
        chEvtSignal(tts_worker_thread, EVT_WAKE_TTS);
        chThdWait(tts_worker_thread);
        tts_worker_thread = nullptr;
    }

    audio::dma::disable();
    return 0;
}
