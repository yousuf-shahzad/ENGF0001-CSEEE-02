// host_test.cpp — laptop-side tests for comms_protocol.h (no Arduino needed).
//   g++ -std=c++17 -Wall -Wextra -o host_test host_test.cpp && ./host_test
// Same acceptance criteria as reference/frame.py; if the two disagree, the spec is ambiguous.

#include "comms_protocol.h"
#include <stdio.h>
#include <string.h>
#include <string>

using namespace comms;

static int failures = 0;

static void check(const char* name, bool cond, const char* detail = "")
{
    printf("%s  %s%s%s\n", cond ? "PASS" : "FAIL", name, (detail[0] && !cond) ? "  [" : "",
           (detail[0] && !cond) ? detail : "");
    if (!cond) failures++;
}

static int feedAll(Parser& p, const char* s, Frame* last = nullptr, int* count = nullptr)
{
    Frame f;
    int n = 0;
    for (const char* c = s; *c; ++c) {
        if (p.push(*c, 0, f)) {
            if (last) *last = f;
            n++;
        }
    }
    if (count) *count = n;
    return n;
}

int main()
{
    char out[128];

    // 1. the example frames printed in PROTOCOL.md must verify
    struct { const char* frame; char type; } examples[] = {
        {"$T17,temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1*C2\n", 'T'},
        {"$C18,act=heat,val=33.0*59\n", 'C'},
        {"$A18,ok*EB\n", 'A'},
        {"$H3*6A\n", 'H'},
    };
    for (auto& ex : examples) {
        Parser p;
        Frame f;
        int n = feedAll(p, ex.frame, &f);
        check((std::string("spec example ") + ex.frame).c_str(),
              n == 1 && f.error == nullptr && f.type == ex.type,
              f.error ? f.error : "no frame");
    }

    // 2. encode matches the reference implementation byte for byte
    uint16_t n = build(out, sizeof(out), 'T', 17, "temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1");
    check("encode telemetry", n > 0 && strcmp(out, "$T17,temp=32.40,temp_sp=33.00,ph=6.82,rpm=910,rpm_sp=900,heat=1,stir=1*C2\n") == 0, out);
    n = build(out, sizeof(out), 'A', 18, "ok");
    check("encode ack", n > 0 && strcmp(out, "$A18,ok*EB\n") == 0, out);

    // 3. round trip: build -> parse -> values intact
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'C', 42, "act=heat,val=37.0");
        feedAll(p, out, &f);
        char v[16] = {0};
        check("round trip command", f.error == nullptr && f.seq == 42 && f.type == 'C' &&
                                    getValue(f, "act", v, sizeof(v)) && strcmp(v, "heat") == 0 &&
                                    getValue(f, "val", v, sizeof(v)) && strcmp(v, "37.0") == 0);
    }

    // 4. single-bit flip -> rejected as crc
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'T', 43, "temp=36.80,rpm=120.0");
        for (int i = 0; out[i]; ++i) if (out[i] == '8') { out[i] = '9'; break; }
        int count = 0;
        feedAll(p, out, &f, &count);
        check("bit flip rejected", count == 1 && f.error && strcmp(f.error, "crc") == 0 && p.crc() == 1);
    }

    // 5. truncated frame, then a good one
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'T', 44, "temp=37.10");
        std::string s(out);
        int n = feedAll(p, s.substr(0, 9).c_str());
        check("truncated frame pending", n == 0);

        // the incomplete buffer is abandoned by tick(), not by the next frame
        bool timedOut = p.tick(BUFFER_TIMEOUT_MS + 1, f);
        check("truncated frame times out", timedOut && f.error && strcmp(f.error, "timeout") == 0);

        Frame g; int count = 0;
        feedAll(p, s.c_str(), &g, &count);
        check("good frame after truncation", count == 1 && g.error == nullptr);
    }

    // 6. junk before a frame is discarded
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'T', 45, "temp=36.00");
        std::string s = std::string("\x00\xff junk ") + out;
        int count = 0;
        feedAll(p, s.c_str(), &f, &count);
        check("resync past junk", count == 1 && f.error == nullptr);
    }

    // 7. 1000 frames, no false rejects
    {
        Parser p; Frame f; int count = 0;
        for (int i = 0; i < 1000; ++i) {
            char payload[32];
            snprintf(payload, sizeof(payload), "temp=%d.00", 20 + i % 20);
            build(out, sizeof(out), 'T', (uint8_t)i, payload);
            count += feedAll(p, out, &f);
        }
        check("1000 back-to-back frames", count == 1000 && p.crc() == 0 && p.lenErr() == 0);
    }

    // 8. unknown key survives (subsystem owners add fields without breaking the link)
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'T', 46, "temp=36.00,newthing=1");
        feedAll(p, out, &f);
        char v[16] = {0};
        check("unknown key passes through", f.error == nullptr && getValue(f, "newthing", v, sizeof(v)));
    }

    // 9. oversized frame refused at build time
    {
        char payload[128];
        memset(payload, 'k', sizeof(payload));
        payload[120] = '\0';
        check("oversized frame refused", build(out, sizeof(out), 'T', 47, payload) == 0);
    }

    // 10. bare flag form used by acks
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'A', 18, "ok");
        feedAll(p, out, &f);
        check("ack flag parsed", f.error == nullptr && hasFlag(f, "ok"));
    }

    // 11. worst-case telemetry payload survives intact (the PAYLOAD_MAX ceiling must not truncate)
    {
        const char* worst = "temp=-127.00,temp_sp=100.00,ph=-14.00,rpm=-30000,rpm_sp=30000,heat=1,stir=1";
        check("worst-case payload fits the ceiling", (int)strlen(worst) <= (int)PAYLOAD_MAX, worst);
        n = build(out, sizeof(out), 'T', 255, worst);
        check("worst-case frame within MAX_FRAME", n > 0 && n <= MAX_FRAME, out);
        Parser p; Frame f;
        feedAll(p, out, &f);
        char v[32] = {0};
        check("worst-case payload intact", f.error == nullptr &&
              getValue(f, "temp", v, sizeof(v)) && strcmp(v, "-127.00") == 0, v);
    }

    // 12. heartbeat reports the bridge's uplink; a bare heartbeat stays legal
    {
        Parser p; Frame f;
        build(out, sizeof(out), 'H', 19, "cloud=0");
        feedAll(p, out, &f);
        char c[4] = {0};
        check("heartbeat carries cloud flag", f.error == nullptr && f.type == 'H' &&
              getValue(f, "cloud", c, sizeof(c)) && strcmp(c, "0") == 0);
        Parser q; Frame g;
        feedAll(q, "$H3*6A\n", &g);
        check("bare heartbeat still accepted", g.error == nullptr && g.type == 'H' &&
              !getValue(g, "cloud", c, sizeof(c)));
    }

    printf("\n%s (%d failure%s)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED",
           failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
