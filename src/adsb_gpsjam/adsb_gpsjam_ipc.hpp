// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef __ADSB_GPSJAM_IPC_H__
#define __ADSB_GPSJAM_IPC_H__

#include <cstdint>

// Private lock-free SPSC IPC struct shared ONLY between adsb_gpsjam.ppmp (M0)
// and adsb_gpsjam.ppbb (M4). Zero dependency on main firmware message.hpp.
struct AdsbGpsJamIPC {
    static constexpr uint32_t kBasebandSampleRate = 2'000'000U;
    static constexpr uint32_t kBasebandBandwidth = 2'500'000U;
    static constexpr int64_t kDefaultFrequencyHz = 1'090'000'000LL;
    static constexpr uint32_t kRingSize = 16U;  // Must be power of 2

    struct Frame {
        uint8_t data[14];  // 112-bit DF17/DF18 Extended Squitter frame (CRC-24 verified)
        uint16_t amp;      // Preamble amplitude proxy
    };

    // M4 -> M0 lock-free ringbuffer indices (monotonically increasing)
    volatile uint32_t write_idx;  // Written only by M4
    volatile uint32_t read_idx;   // Written only by M0

    // M4 -> M0 live telemetry counters
    volatile uint32_t total_preambles;  // All Mode-S preamble candidates
    volatile uint32_t adsb_frames;      // Valid CRC-24 DF17/DF18 frames
    volatile uint32_t dropped_frames;   // Dropped due to full M0 ring

    Frame ring[kRingSize];
};

#endif /* __ADSB_GPSJAM_IPC_H__ */
