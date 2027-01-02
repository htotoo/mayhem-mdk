// SPDX-License-Identifier: GPL-2.0-or-later
// Shared IPC between Cortex-M0 touchscreen UI and Cortex-M4 8-voice
// fixed-point Karplus-Strong plucked-string synthesizer.

#pragma once

#include <cstddef>
#include <cstdint>

struct KsPluckEvent {
    uint16_t freq_x10;   // Target pitch in 0.1 Hz units (e.g. 4400 = 440.0 Hz)
    uint8_t voice;       // String index 0..7
    uint8_t velocity;    // 1..100 pluck strength
    uint8_t pluck_pos;   // 10..90% along string (left=warm neck, right=bright bridge)
    uint8_t pad[3];
};

struct KsSynthIPC {
    static constexpr uint32_t kAudioSampleRate = 24000U;
    static constexpr size_t kNumStrings = 8U;
    static constexpr size_t kQueueSize = 16U;  // Power of 2 lock-free ring queue

    // Instrument presets
    static constexpr uint8_t kInstGuitar = 0U;
    static constexpr uint8_t kInstHarp = 1U;
    static constexpr uint8_t kInstKoto = 2U;
    static constexpr uint8_t kInstBass = 3U;
    static constexpr uint8_t kInstSitar = 4U;
    static constexpr uint8_t kInstBanjo = 5U;

    // Decay modes: 0=Short, 1=Medium, 2=Long
    uint8_t instrument;
    uint8_t decay_mode;
    uint8_t octave_shift;  // 0 = normal, 1 = -1 oct (bass)
    uint8_t reserved;

    volatile uint32_t mute_seq;  // Increment to palm-mute all strings immediately

    // Lock-free single-producer (M0) / single-consumer (M4) pluck event queue
    KsPluckEvent queue[kQueueSize];
    volatile uint32_t queue_head;  // Written by M0
    volatile uint32_t queue_tail;  // Written by M4

    // Live telemetry (M4 -> M0)
    volatile uint8_t string_env[kNumStrings];  // 0..100 per-string live amplitude for UI vibration
    volatile uint16_t audio_level;             // 0..100 master VU level
    volatile uint16_t active_voices;
};
