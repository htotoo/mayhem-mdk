// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef __ADSB_RAW_IPC_H__
#define __ADSB_RAW_IPC_H__

#include <cstdint>

// Private lock-free SPSC IPC struct shared ONLY between adsb_raw.ppmp (M0)
// and adsb_raw.ppbb (M4). Zero dependency on main firmware message.hpp.
struct AdsbRawIPC {
    static constexpr uint32_t kBasebandSampleRate = 2'000'000U;
    static constexpr uint32_t kBasebandBandwidth = 2'500'000U;
    static constexpr int64_t kDefaultFrequencyHz = 1'090'000'000LL;
    static constexpr uint32_t kRingSize = 16U;  // Must be power of 2

    struct Frame {
        uint8_t data[14];  // Up to 112 bits (14 bytes); 56-bit frames use 7 bytes
        uint8_t len;       // 7 or 14 bytes
        uint8_t crc_ok;    // 1 if Mode-S CRC-24 == 0 and ICAO != 0, else 0
        uint16_t amp;      // Preamble peak sum (signal strength proxy)
    };

    // M0 -> M4 configuration
    volatile uint8_t crc_filter;  // 1 = push CRC-OK frames only, 0 = push all decoded frames
    volatile uint8_t paused;      // 1 = pause pushing frames to ringbuffer
    uint8_t reserved[2];

    // M4 -> M0 lock-free ringbuffer indices (monotonically increasing)
    volatile uint32_t write_idx;  // Written only by M4
    volatile uint32_t read_idx;   // Written only by M0

    // M4 -> M0 live telemetry counters
    volatile uint32_t total_frames;    // All preamble-decoded frames
    volatile uint32_t crc_ok_frames;   // Valid CRC-24 frames
    volatile uint32_t dropped_frames;  // Frames dropped because M0 ring was full

    Frame ring[kRingSize];
};

#endif /* __ADSB_RAW_IPC_H__ */
