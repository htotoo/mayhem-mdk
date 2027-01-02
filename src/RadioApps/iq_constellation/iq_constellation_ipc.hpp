// SPDX-License-Identifier: GPL-2.0-or-later
// Private IPC shared between iq_constellation.ppmp (M0) and iq_constellation.ppbb (M4).

#ifndef __IQ_CONSTELLATION_IPC_H__
#define __IQ_CONSTELLATION_IPC_H__

#include <cstdint>

struct IqPoint {
    int8_t i;  // Scaled I coordinate (-127..+127, +/-100 = unit circle)
    int8_t q;  // Scaled Q coordinate (-127..+127, +/-100 = unit circle)
};

struct IqConstellationIPC {
    static constexpr uint32_t kBasebandSampleRate = 3'072'000U;
    static constexpr uint32_t kFramePoints = 256U;

    // Channel bandwidth presets (all decimated cleanly from 3.072 MHz with -fs/4 DC-spike rejection)
    static constexpr uint8_t kBw750k = 0U;
    static constexpr uint8_t kBw200k = 1U;
    static constexpr uint8_t kBw80k = 2U;
    static constexpr uint8_t kBw25k = 3U;
    static constexpr uint8_t kBw12k5 = 4U;
    static constexpr uint8_t kBw6k = 5U;

    // Display gain modes
    static constexpr uint8_t kGainAuto = 0U;
    static constexpr uint8_t kGain1x = 1U;
    static constexpr uint8_t kGain2x = 2U;
    static constexpr uint8_t kGain4x = 3U;
    static constexpr uint8_t kGain8x = 4U;
    static constexpr uint8_t kGain16x = 5U;

    // M0 -> M4 configuration
    volatile uint32_t config_seq;
    volatile uint8_t bw_index;     // 0..5 (kBw750k..kBw6k)
    volatile uint8_t gain_mode;    // 0=Auto, 1..5 = 1x..16x manual
    volatile uint8_t avg_count;    // 1, 2, 4, or 8 sample coherent boxcar average
    volatile uint8_t vector_mode;  // 0=strided frame coverage (Dots), 1=contiguous burst (Vector)

    // M4 -> M0 double-buffered constellation frames + telemetry
    volatile uint32_t frame_seq;
    volatile uint8_t ready_buf;   // 0 or 1: latest completed buffer in frames[]
    volatile uint8_t rf_level;    // 0..100 normalized RF channel strength
    volatile uint8_t peak_pct;    // 0..100 peak radius relative to unit circle
    volatile uint8_t spread_pct;  // 0..100 radial envelope spread (low=FM/FSK, high=AM/OOK)
    volatile uint8_t clipped;     // 1 if raw ADC saturated during frame
    volatile uint8_t reserved[3];

    IqPoint frames[2][kFramePoints];
};

#endif /* __IQ_CONSTELLATION_IPC_H__ */
