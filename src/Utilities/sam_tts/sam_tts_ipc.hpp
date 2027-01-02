// SPDX-License-Identifier: GPL-2.0-or-later
// Private shared IPC structure between the Cortex-M0 UI and the Cortex-M4
// real-time SAM (Software Automatic Mouth) TTS synthesizer baseband.

#pragma once

#include <cstdint>

struct SamTtsIPC {
    static constexpr uint32_t kAudioSampleRate = 24000U;
    static constexpr uint32_t kSamSampleRate = 22050U;
    static constexpr uint32_t kMaxTextLen = 120U;

    static constexpr uint32_t kStateIdle = 0U;
    static constexpr uint32_t kStateSpeaking = 1U;
    static constexpr uint32_t kStateError = 2U;

    // M0 -> M4 command payload
    char text[kMaxTextLen];
    uint8_t speed;      // SAM speed (default 72, lower = faster)
    uint8_t pitch;      // SAM pitch (default 64, lower = higher)
    uint8_t mouth;      // SAM mouth formant (default 128)
    uint8_t throat;     // SAM throat formant (default 128)
    uint8_t singmode;   // 0 = normal speech, 1 = sing mode
    uint8_t reserved[3];

    volatile uint32_t speak_seq;  // Increment to start speaking `text` immediately
    volatile uint32_t stop_seq;   // Increment to interrupt current speech immediately

    // M4 -> M0 live telemetry
    volatile uint32_t state;
    volatile uint32_t ack_seq;
    volatile uint32_t samples_played;
    volatile uint16_t audio_level;  // 0..100 live VU meter
    volatile uint16_t pad;
};
