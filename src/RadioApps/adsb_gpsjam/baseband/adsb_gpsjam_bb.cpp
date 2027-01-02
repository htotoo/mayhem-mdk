// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone Cortex-M4 1090 MHz ADS-B Extended Squitter (DF17/DF18) demodulator
// for GPS jamming / interference detection (adsb_gpsjam.ppbb).

#include "adsb_gpsjam_ipc.hpp"
#include "standalone_baseband.hpp"
#include "hal.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr size_t kPreambleLen = 16;

// Mode-S 24-bit CRC check for 112-bit (14-byte) frames (returns 0 if valid).
uint32_t check_mode_s_crc24_112(const uint8_t* raw_data) {
    static constexpr uint32_t kCrcPoly = 0x1205FFFU;
    static constexpr uint8_t kDataLen = 11U;

    uint8_t buf[14] = {};
    std::memcpy(buf, raw_data, kDataLen);

    for (uint8_t c = 0; c < kDataLen; ++c) {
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
        (static_cast<uint32_t>(buf[11]) << 16) |
        (static_cast<uint32_t>(buf[12]) << 8) |
        static_cast<uint32_t>(buf[13]);
    const uint32_t received =
        (static_cast<uint32_t>(raw_data[11]) << 16) |
        (static_cast<uint32_t>(raw_data[12]) << 8) |
        static_cast<uint32_t>(raw_data[13]);

    return (received ^ computed) & 0xFFFFFFU;
}

class AdsbGpsJamProcessor : public standalone_bb::Processor {
   public:
    void execute(const buffer_c8_t& buffer) override {
        auto* ipc = standalone_bb::ipc<AdsbGpsJamIPC>();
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

            for (size_t c = 0; c < kPreambleLen; ++c) {
                shifter_[c] = shifter_[c + 1];
            }
            shifter_[kPreambleLen] = mag;

            // Mode-S / ADS-B 8 us preamble pattern (16 samples at 2 Msps)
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

        // Immediate wakeup on valid DF17/DF18 frame, or ~4 Hz heartbeat for live stats.
        if (pushed_any || ((++blocks_ & 255U) == 0U)) {
            standalone_bb::signal_host();
        }
    }

   private:
    bool publish_frame(AdsbGpsJamIPC& ipc, uint8_t len) {
        ipc.total_preambles = ipc.total_preambles + 1U;

        // Only 112-bit Extended Squitter (DF17 / DF18) carries ADS-B NIC / NACp / SIL.
        if (len != 14U) {
            return false;
        }
        const uint8_t df = static_cast<uint8_t>(frame_bytes_[0] >> 3);
        if (df != 17U && df != 18U) {
            return false;
        }
        const uint32_t icao =
            (static_cast<uint32_t>(frame_bytes_[1]) << 16) |
            (static_cast<uint32_t>(frame_bytes_[2]) << 8) |
            static_cast<uint32_t>(frame_bytes_[3]);
        if (icao == 0U || check_mode_s_crc24_112(frame_bytes_) != 0U) {
            return false;
        }

        ipc.adsb_frames = ipc.adsb_frames + 1U;

        const uint32_t wr = ipc.write_idx;
        const uint32_t rd = ipc.read_idx;
        if ((wr - rd) >= AdsbGpsJamIPC::kRingSize) {
            ipc.dropped_frames = ipc.dropped_frames + 1U;
            return false;
        }

        AdsbGpsJamIPC::Frame& slot = ipc.ring[wr & (AdsbGpsJamIPC::kRingSize - 1U)];
        std::memcpy(slot.data, frame_bytes_, 14U);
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
    static AdsbGpsJamProcessor processor;
    standalone_bb::run(processor, baseband::Direction::Receive, AdsbGpsJamIPC::kBasebandSampleRate, true);
    return 0;
}
