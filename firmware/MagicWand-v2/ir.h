// ir.h — TSAL6100 transmitter (hardware carrier) and TSMP98000 learning. Codes are raw:
// microsecond durations, mark first, alternating mark/space.
#pragma once
#include <stdint.h>

namespace ir {
void begin();
int timerIndex();                                     // TIMERn used for the carrier (-1 = none)
void send(uint16_t khz, const uint16_t* d, int n);    // blocking, LED LOW afterwards
void off();                                           // LED and receiver off

void learnStart();
int learnPoll(uint16_t& khz, uint16_t* d, int max);   // 0 waiting, >0 = durations captured, -1 timeout

// Factory encoders. Bits in sending order, MSB-first per hex digit (as tools/IrDump prints them).
enum Proto : uint8_t { kNec, kSamsung, kRca };
int fromHex(Proto p, const char* hex, uint16_t* d, int max, uint16_t& khz);
int sony12(uint8_t cmd, uint8_t addr, uint16_t* d, int max, uint16_t& khz);   // 3 frames, 40 kHz
}  // namespace ir
