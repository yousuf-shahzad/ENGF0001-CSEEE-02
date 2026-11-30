// comms_protocol.h — Challenge 2 Arduino <-> ESP32 frame format, v0.1
//
// Deliberately plain C++ with no Arduino headers, so it compiles and is unit-tested
// on a laptop (see host_test.cpp) as well as in the Arduino IDE.
// Both boards include THIS FILE, unchanged. If you find yourself editing it for one
// side only, the contract has been broken.
//
//   $<TYPE><SEQ>,<key=value>[,...]*<CRC8>\n
//   $T17,temp=36.80,ph=7.02,rpm=120.0*DB
//
// CRC-8/ATM: poly 0x07, init 0x00, no reflection, no final xor.

#ifndef COMMS_PROTOCOL_H
#define COMMS_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

namespace comms {

static const uint16_t MAX_FRAME   = 96;   // bytes including $ and \n
static const uint8_t  MAX_PAIRS   = 10;
// Worst-case telemetry payload is 75 characters ("temp=-127.00,temp_sp=100.00,ph=-14.00," ...),
// so 72 truncated silently: snprintf cut the text and the CRC was then computed over the cut,
// making the frame verify while carrying wrong numbers.
//
// 86 is the honest ceiling: MAX_FRAME (96) minus the widest header ($T255, = 6) and trailer
// (*FF\n = 4). The static_assert below keeps this arithmetic from drifting the next time someone
// changes a limit — an earlier draft of this comment said 88, which does not fit.
static const uint16_t PAYLOAD_MAX = 86;
static_assert(PAYLOAD_MAX + 10 <= MAX_FRAME, "PAYLOAD_MAX leaves no room for frame overhead");

static const unsigned long TELEMETRY_MS      = 500;
static const unsigned long ACK_TIMEOUT_MS    = 100;
static const unsigned long HEARTBEAT_MS      = 1000;
static const unsigned long BUFFER_TIMEOUT_MS = 200;

inline uint8_t crc8(const char* data, size_t n)
{
    uint8_t crc = 0x00;
    for (size_t i = 0; i < n; ++i) {
        crc ^= (uint8_t)data[i];
        for (uint8_t b = 0; b < 8; ++b)
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
    }
    return crc;
}

// Encode one frame into `out`. Returns the byte count, or 0 if it does not fit.
inline uint16_t build(char* out, size_t outsz, char type, uint8_t seq, const char* payload)
{
    char body[MAX_FRAME];
    int n = 0;
    if (payload && payload[0])
        n = snprintf(body, sizeof(body), "%c%u,%s", type, (unsigned)seq, payload);
    else
        n = snprintf(body, sizeof(body), "%c%u", type, (unsigned)seq);
    if (n <= 0 || (size_t)n >= sizeof(body)) return 0;

    int total = snprintf(out, outsz, "$%s*%02X\n", body, (unsigned)crc8(body, (size_t)n));
    if (total <= 0 || (size_t)total >= outsz || (size_t)total > MAX_FRAME) return 0;
    return (uint16_t)total;
}

struct Frame {
    char        type;          // 'T','C','A','E','H'
    uint8_t     seq;
    char        payload[PAYLOAD_MAX + 1];
    bool        hasPayload;
    const char* error;         // nullptr == valid
    Frame() : type(0), seq(0), hasPayload(false), error(nullptr) { payload[0] = '\0'; }
};

class Parser {
public:
    Parser() { reset(); }

    void reset()
    {
        inFrame = false;
        len = 0;
        countOk = countCrc = countLen = countTimeout = 0;
        buf[0] = '\0';
    }

    // Feed one received byte. Returns true when `out` holds a completed frame.
    // The frame is returned even when it is invalid — check out.error.
    bool push(char c, unsigned long now, Frame& out)
    {
        if (!inFrame) {
            if (c == '$') { inFrame = true; len = 0; lastByte = now; }
            return false;
        }
        lastByte = now;
        if (c == '\n') { inFrame = false; return close(out); }

        if (len >= MAX_FRAME) {           // overrun: drop and wait for the next '$'
            inFrame = false;
            countLen++;
            return false;
        }
        buf[len++] = c;
        return false;
    }

    // Call often; abandons a frame that stopped mid-flight (truncated / unplugged).
    bool tick(unsigned long now, Frame& out)
    {
        if (inFrame && (now - lastByte) > BUFFER_TIMEOUT_MS) {
            inFrame = false;
            countTimeout++;
            out = Frame();
            out.error = "timeout";
            return true;
        }
        return false;
    }

    uint16_t ok()       const { return countOk; }
    uint16_t crc()      const { return countCrc; }
    uint16_t lenErr()   const { return countLen; }
    uint16_t timeouts() const { return countTimeout; }

private:
    bool close(Frame& out)
    {
        out = Frame();
        buf[len] = '\0';

        char* star = strrchr(buf, '*');
        if (!star || strlen(star + 1) != 2) { countLen++; out.error = "len"; return true; }

        *star = '\0';
        char expect[3];
        snprintf(expect, sizeof(expect), "%02X", (unsigned)crc8(buf, strlen(buf)));
        if (strcmp(expect, star + 1) != 0 &&
            !(expect[0] == star[1] && expect[1] == star[2])) {   // case-insensitive fallback
            countCrc++; out.error = "crc"; return true;
        }

        out.type = buf[0];
        if (!strchr("TCAEH", out.type)) { out.error = "type"; return true; }

        out.seq = (uint8_t)atoi(buf + 1);
        char* comma = strchr(buf, ',');
        if (comma) {
            strncpy(out.payload, comma + 1, PAYLOAD_MAX);
            out.payload[PAYLOAD_MAX] = '\0';
            out.hasPayload = true;
        }
        out.error = nullptr;
        countOk++;
        return true;
    }

    char          buf[MAX_FRAME + 1];
    uint16_t      len;
    bool          inFrame;
    unsigned long lastByte;
    uint16_t      countOk, countCrc, countLen, countTimeout;
};

// Fetch a key from "act=heat,val=37.0". Returns false when absent.
inline bool getValue(const Frame& f, const char* key, char* out, size_t outsz)
{
    if (!f.hasPayload) return false;
    const char* p = f.payload;
    const size_t klen = strlen(key);
    while (*p) {
        const char* comma = strchr(p, ',');
        const size_t seglen = comma ? (size_t)(comma - p) : strlen(p);
        if (seglen > klen && p[klen] == '=' && strncmp(p, key, klen) == 0) {
            size_t vlen = seglen - klen - 1;
            if (vlen >= outsz) vlen = outsz - 1;
            memcpy(out, p + klen + 1, vlen);
            out[vlen] = '\0';
            return true;
        }
        if (!comma) break;
        p = comma + 1;
    }
    return false;
}

// True when the frame carries the bare flag word (used by acks: "$A18,ok").
inline bool hasFlag(const Frame& f, const char* flag)
{
    if (!f.hasPayload) return false;
    const char* p = f.payload;
    const size_t flen = strlen(flag);
    while (*p) {
        const char* comma = strchr(p, ',');
        const size_t seglen = comma ? (size_t)(comma - p) : strlen(p);
        if (seglen == flen && strncmp(p, flag, flen) == 0) return true;
        if (!comma) break;
        p = comma + 1;
    }
    return false;
}

}  // namespace comms

#endif  // COMMS_PROTOCOL_H
