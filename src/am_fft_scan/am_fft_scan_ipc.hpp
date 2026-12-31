// SPDX-License-Identifier: GPL-2.0-or-later
// Private IPC shared between am_fft_scan.ppmp (M0) and am_fft_scan.ppbb (M4).

#ifndef __AM_FFT_SCAN_IPC_H__
#define __AM_FFT_SCAN_IPC_H__

#include <cstdint>

struct AmFftScanIPC {
    static constexpr uint32_t kSampleRateHz = 3'072'000U;
    static constexpr uint32_t kAudioSampleRateHz = 48'000U;
    static constexpr uint32_t kFftBins = 256U;
    // 3,072,000 / 256 = 12,000 Hz per FFT bin
    static constexpr uint32_t kBinWidthHz = kSampleRateHz / kFftBins;

    static constexpr uint8_t kModeScan = 0U;    // Wideband 256-pt FFT capture, audio muted
    static constexpr uint8_t kModeListen = 1U;  // -fs/4 6 kHz AM voice demod -> 48 kHz I2S audio

    // M0 -> M4 commands
    volatile uint32_t cmd_seq;       // Incremented whenever mode or hop changes
    volatile uint8_t mode;           // kModeScan or kModeListen
    volatile uint8_t audio_unmute;   // 1 = unmute AM voice audio, 0 = squelch muted
    volatile uint8_t hop_tag;        // Echoed back with completed FFT frame so M0 knows which hop it belongs to
    volatile uint8_t reserved_cmd;

    // M4 -> M0 scan frame results (updated once per hop after PLL settle + FFT averaging)
    volatile uint32_t fft_seq;       // Incremented when a settled FFT frame for hop_tag is ready
    volatile uint8_t fft_hop_tag;    // Matches cmd's hop_tag
    volatile uint8_t fft_floor_u8;   // Median/trimmed noise floor of this hop (0..255, ~0.31 dB/step)
    volatile uint8_t fft_clipped;    // 1 if ADC saturated during capture
    volatile uint8_t reserved_fft;
    uint8_t fft_bins[kFftBins];      // FFT-shifted magnitude (0..255 -> -82..-2 dBFS)

    // M4 -> M0 live AM listen telemetry (~30 Hz while in kModeListen)
    volatile uint32_t listen_seq;
    volatile uint8_t carrier_u8;      // In-channel AM carrier strength on same 0..255 dBFS scale
    volatile uint8_t audio_level;     // 0..100 normalized voice audio VU
    volatile uint8_t listen_clipped;  // 1 if ADC clipped during listen
    volatile uint8_t voice_low_u8;    // 300-1150 Hz voice body energy (0..255)
    volatile uint8_t voice_high_u8;   // 1150-3000 Hz whistle/hiss energy (0..255)
    volatile uint8_t voice_zcr_10hz;  // Demodulated audio zero-crossing freq in 10 Hz units (0..255 -> 0..2550 Hz)
    volatile uint8_t reserved_rx[2];
};

#endif /* __AM_FFT_SCAN_IPC_H__ */
