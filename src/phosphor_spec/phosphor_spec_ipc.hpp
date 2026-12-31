// SPDX-License-Identifier: GPL-2.0-or-later
// Private IPC shared between phosphor_spec.ppmp (M0) and phosphor_spec.ppbb (M4).

#ifndef __PHOSPHOR_SPEC_IPC_H__
#define __PHOSPHOR_SPEC_IPC_H__

#include <cstdint>

struct PhosphorSpecIPC {
    static constexpr uint32_t kFftBins = 256U;
    static constexpr uint32_t kSlicesPerFrame = 8U;

    // Selectable real-time spans
    static constexpr uint8_t kSpan20M = 0U;    // 20 MHz direct Zero-IF
    static constexpr uint8_t kSpan10M = 1U;    // 10 MHz direct Zero-IF
    static constexpr uint8_t kSpan5M = 2U;     // 5 MHz direct Zero-IF
    static constexpr uint8_t kSpan2M5 = 3U;    // 2.5 MHz direct Zero-IF
    static constexpr uint8_t kSpan1M = 4U;     // 1.0 MHz (4 MHz ADC / 4 FS4)
    static constexpr uint8_t kSpan500k = 5U;   // 500 kHz (4 MHz ADC / 8 FS4)

    // M0 -> M4 configuration
    volatile uint32_t config_seq;
    volatile uint8_t span_index;  // 0..5 (kSpan20M..kSpan500k)
    volatile uint8_t reserved_cfg[3];

    // M4 -> M0 double-buffered multi-slice real-time FFT bundle + telemetry
    volatile uint32_t frame_seq;
    volatile uint32_t ffts_per_sec;   // Measured real-time FFT throughput
    volatile uint8_t ready_buf;       // 0 or 1: completed buffer in slices[]
    volatile uint8_t noise_floor_u8;  // Estimated frame median/floor (0..255)
    volatile uint8_t peak_bin;        // Strongest FFT bin (0..255, DC-centered)
    volatile uint8_t peak_val_u8;     // Strongest bin magnitude (0..255)
    volatile uint8_t clipped;         // 1 if raw ADC saturated during frame
    volatile uint8_t reserved_st[3];

    // 8 sub-window peak spectra per ~45 ms frame (2 * 8 * 256 = 4,096 bytes)
    // Preserves short FHSS/BLE/drone hops without averaging them into the noise floor.
    uint8_t slices[2][kSlicesPerFrame][kFftBins];
};

#endif /* __PHOSPHOR_SPEC_IPC_H__ */
