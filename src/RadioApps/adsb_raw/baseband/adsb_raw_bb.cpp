// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone Cortex-M4 ADS-B / Mode-S 1090 MHz raw frame demodulator (adsb_raw.ppbb).
// Uses Mayhem's 2 Msps preamble detector + PPM bit slicer + Mode-S CRC-24 checker
// with zero message.hpp or portapack_shared_memory.hpp dependency.

#include "adsb_raw_ipc.hpp"
#include "standalone_baseband.hpp"
#include "hal.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr size_t kPreambleLen = 16;

// Mode-S 24-bit CRC check (returns 0 if valid).
uint32_t check_mode_s_crc24(const uint8_t* raw_data, uint8_t frame_bytes) {
    static constexpr uint32_t kCrcPoly = 0x1205FFFU;
    const uint8_t data_len = (frame_bytes == 14U) ? 11U : 4U;

    uint8_t buf[14] = {};
    std::memcpy(buf, raw_data, data_len);

    for (uint8_t c = 0; c < data_len; ++c) {
        for (uint8_t b = 0; b < 8U; ++b) {
            if ((buf[c] << b) & 0x80U) {
                for (uint8_t s = 0; s < 25U; ++s) {
                    if ((kCrcPoly >> s) & 1U) {
                        const uint8_t bitn = static_cast<uint8_t>((c * 8U) + b + s);
                        buf[bitn >> 3] ^= static_cast<uint8_t>(0x80U >> (bitn & 7U));
                    }
                }
            }
        }
    }

    const uint32_t computed =
        (static_cast<uint32_t>(buf[data_len]) << 16) |
        (static_cast<uint32_t>(buf[data_len + 1]) << 8) |
        static_cast<uint32_t>(buf[data_len + 2]);
    const uint32_t received =
        (static_cast<uint32_t>(raw_data[data_len]) << 16) |
        (static_cast<uint32_t>(raw_data[data_len + 1]) << 8) |
        static_cast<uint32_t>(raw_data[data_len + 2]);

    return (received ^ computed) & 0xFFFFFFU;
}

class AdsbRawProcessor : public standalone_bb::Processor {
   public:
    void execute(const buffer_c8_t& buffer) override {
        // Called at 2,000,000 / 2048 = ~977 Hz (each sample = 500 ns, 1 bit = 2 samples = 1 us).
        auto* ipc = standalone_bb::ipc<AdsbRawIPC>();
        if (!ipc) {
            return;
        }

        bool pushed_any = false;

        for (size_t i = 0; i < buffer.count; ++i) {
            const int32_t re = buffer.p[i].real();
            const int32_t im = buffer.p[i].imag();
            const uint32_t mag = static_cast<uint32_t>((re * re) + (im * im));

            if (decoding_) {
                if ((sample_count_ & 1U) == 1U) {
                    const uint8_t bit = (prev_mag_ > mag) ? 1U : 0U;
                    byte_ = static_cast<uint8_t>((byte_ << 1) | bit);
                    bit_count_++;

                    if ((bit_count_ & 7U) == 0U) {
                        if (frame_idx_ < 14U) {
                            frame_bytes_[frame_idx_++] = byte_;
                        }

                        if (bit_count_ == 8U) {
                            msg_bits_ = (byte_ & 0x80U) ? 112U : 56U;
                        } else if (bit_count_ >= msg_bits_) {
                            if (publish_frame(*ipc, frame_idx_)) {
                                pushed_any = true;
                            }
                            decoding_ = false;
                        }
                    }
                }
                sample_count_++;
            }

            // Shift 16-sample preamble window
            for (size_t c = 0; c < kPreambleLen; ++c) {
                shifter_[c] = shifter_[c + 1];
            }
            shifter_[kPreambleLen] = mag;

            // Mode-S / ADS-B 8 us preamble pattern (16 samples at 2 Msps):
            //   0123456789ABCDEF
            //   _-_-____-_-_____
            if (shifter_[0] < shifter_[1] &&
                shifter_[1] > shifter_[2] &&
                shifter_[2] < shifter_[3] &&
                shifter_[3] > shifter_[4] &&
                shifter_[4] < shifter_[1] &&
                shifter_[5] < shifter_[1] &&
                shifter_[6] < shifter_[1] &&
                shifter_[7] < shifter_[1] &&
                shifter_[8] > shifter_[9] &&
                shifter_[9] < shifter_[10] &&
                shifter_[10] > shifter_[11]) {
                const uint32_t this_amp = shifter_[1] + shifter_[3] + shifter_[8] + shifter_[10];
                const uint32_t high = this_amp / 9U;
                if (shifter_[5] < high &&
                    shifter_[6] < high &&
                    shifter_[12] < high &&
                    shifter_[13] < high &&
                    shifter_[14] < high) {
                    if (!decoding_ || (this_amp > amp_)) {
                        decoding_ = true;
                        amp_ = this_amp;
                        sample_count_ = 0;
                        bit_count_ = 0;
                        byte_ = 0;
                        msg_bits_ = 112U;
                        frame_idx_ = 0;
                    }
                }
            }

            prev_mag_ = mag;
        }

        // Notify M0 immediately on new frame, or ~4 Hz heartbeat for live stats counter.
        if (pushed_any || ((++blocks_ & 255U) == 0U)) {
            standalone_bb::signal_host();
        }
    }

   private:
    bool publish_frame(AdsbRawIPC& ipc, uint8_t len) {
        ipc.total_frames = ipc.total_frames + 1U;

        const uint32_t crc = check_mode_s_crc24(frame_bytes_, len);
        const uint32_t icao =
            (static_cast<uint32_t>(frame_bytes_[1]) << 16) |
            (static_cast<uint32_t>(frame_bytes_[2]) << 8) |
            static_cast<uint32_t>(frame_bytes_[3]);
        const bool crc_ok = (crc == 0U) && (icao != 0U);

        if (crc_ok) {
            ipc.crc_ok_frames = ipc.crc_ok_frames + 1U;
        }

        if (ipc.paused) {
            return false;
        }
        if (ipc.crc_filter && !crc_ok) {
            return false;
        }

        const uint32_t wr = ipc.write_idx;
        const uint32_t rd = ipc.read_idx;
        if ((wr - rd) >= AdsbRawIPC::kRingSize) {
            ipc.dropped_frames = ipc.dropped_frames + 1U;
            return false;
        }

        AdsbRawIPC::Frame& slot = ipc.ring[wr & (AdsbRawIPC::kRingSize - 1U)];
        std::memcpy(slot.data, frame_bytes_, len);
        if (len < 14U) {
            std::memset(slot.data + len, 0, 14U - len);
        }
        slot.len = len;
        slot.crc_ok = crc_ok ? 1U : 0U;
        const uint32_t scaled_amp = amp_ >> 4;
        slot.amp = static_cast<uint16_t>((scaled_amp > 65535U) ? 65535U : scaled_amp);

        __DMB();
        ipc.write_idx = wr + 1U;
        return true;
    }

    uint32_t shifter_[kPreambleLen + 1]{};
    uint8_t frame_bytes_[14]{};
    uint32_t prev_mag_{0};
    uint32_t amp_{0};
    uint32_t blocks_{0};
    uint8_t frame_idx_{0};
    uint8_t byte_{0};
    size_t sample_count_{0};
    size_t bit_count_{0};
    size_t msg_bits_{112U};
    bool decoding_{false};
};

}  // namespace

int main() {
    static AdsbRawProcessor processor;
    standalone_bb::run(processor, baseband::Direction::Receive, AdsbRawIPC::kBasebandSampleRate, true);
    return 0;
}
