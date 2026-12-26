// Runs without Bluetooth or a heater: checks packets and command handling
// against bytes worked out by hand and against the simulator.
#include <cstdio>

#include "../src/session.h"
#include "../src/simulator.h"

using namespace heater;

static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { ++failures; std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static void Commands() {
    CHECK((BuildCommand(1234, Command::Poll, 0) ==
           CommandFrame{0xAA, 0x55, 0x0C, 0x22, 0x01, 0x00, 0x00, 0x2F}));
    CHECK((BuildCommand(1234, Command::SetPower, 1) ==
           CommandFrame{0xAA, 0x55, 0x0C, 0x22, 0x03, 0x01, 0x00, 0x32}));
    CHECK((BuildCommand(1234, Command::SetPower, 0) ==
           CommandFrame{0xAA, 0x55, 0x0C, 0x22, 0x03, 0x00, 0x00, 0x31}));
    CHECK((BuildCommand(9999, Command::SetValue, 36) ==  // checksum wraps past 255
           CommandFrame{0xAA, 0x55, 0x63, 0x63, 0x04, 0x24, 0x00, 0xEE}));
    CHECK((BuildCommand(7, Command::SetMode, 2) ==
           CommandFrame{0xAA, 0x55, 0x00, 0x07, 0x02, 0x02, 0x00, 0x0B}));
}

static void Units() {
    CHECK(ToFahrenheit(0) == 32 && ToFahrenheit(100) == 212 && ToFahrenheit(-40) == -40);
    CHECK(ToFahrenheit(8) == 46 && ToFahrenheit(22) == 72 && ToFahrenheit(36) == 97);
    CHECK(ToFahrenheit(-5) == 23 && ToFahrenheit(-20) == -4);
}

static void Packets() {
    // On, heating, 300 m, level mode 5, 12.6 V, shell 200 C, room -5 C.
    uint8_t p[18] = {0xAA, 0x55, 0x01, 0x01, 0x00, 0x03, 0x2C, 0x01, 0x01,
                     0x05, 0x04, 0x7E, 0x00, 0xC8, 0x00, 0xFB, 0xFF, 0x7B};
    auto s = ParseStatus(p, sizeof p);
    CHECK(s.has_value());
    if (s) {
        CHECK(s->state == RunState::On && s->step == 3 && s->altitudeM == 300);
        CHECK(s->mode == RunMode::Level && s->setValue == 5 && s->activeLevel == 5);
        CHECK(s->supplyVolts > 12.59 && s->supplyVolts < 12.61);
        CHECK(s->shellTempC == 200 && s->roomTempC == -5);
    }
    p[9] = 6;
    CHECK(!ParseStatus(p, sizeof p));  // checksum no longer fits
    p[9] = 5;
    for (size_t n = 0; n < sizeof p; ++n) CHECK(!ParseStatus(p, n));

    Simulator sim;
    sim.variantHeader = 0x66;
    sim.state = 2;
    sim.fault = 6;
    sim.mode = 2;
    auto v = sim.StatusPacket(1);
    auto t = ParseStatus(v.data(), v.size());
    CHECK(t && t->state == RunState::Fault && t->faultDisplay == 6);
    CHECK(t && t->mode == RunMode::Temperature && t->setValue == 22 && t->activeLevel == 3);

    sim.state = 7;
    v = sim.StatusPacket(1);
    CHECK(!ParseStatus(v.data(), v.size()));
}

// A session wired to a simulator. Each step is one visit, `gap` ms apart.
struct Rig {
    Session session;
    Simulator sim;
    uint64_t now = 1000, gap = 32000;
    int startFrames = 0, stopFrames = 0, valueFrames = 0, lastValue = -1;
    bool reachable = true;   // the frame arrives
    bool answers = true;     // the reply comes back

    Rig() { Visit(); }
    void Visit(int visits = 1) {
        while (visits--) {
            now += gap;
            for (uint64_t t = 0; t < gap; t += 1000) sim.AdvanceOneSecond();
            session.Expire(now);
            const CommandFrame f = session.BeginVisit(now);
            if (f[4] == 3) ++(f[5] ? startFrames : stopFrames);
            if (f[4] == 4) { ++valueFrames; lastValue = f[5]; }
            const auto r = reachable ? sim.Handle(f.data(), f.size()) : std::nullopt;
            if (r && answers) session.OnPacket(r->data(), r->size(), now);
            else session.OnNoAnswer();
        }
    }
    void Heat() { session.RequestPower(true, now); Visit(3); }
};

static void NormalUse() {
    Rig r;
    CHECK(r.session.Fresh(r.now) && r.session.Last()->state == RunState::Off);
    CHECK(!r.session.Urgent(r.now));
    CHECK(!r.session.RequestAdjust(1, r.now));      // off: only power works
    CHECK(!r.session.RequestToggleMode(r.now));
    CHECK(!r.session.RequestPower(false, r.now));   // already off

    CHECK(r.session.RequestPower(true, r.now) && r.session.Urgent(r.now));
    CHECK(!r.session.RequestPower(true, r.now));    // no double start
    r.Visit();
    CHECK(r.startFrames == 1 && !r.session.Busy() && r.sim.state == 1);
    r.Visit(2);
    CHECK(r.session.Last()->step == 3 && r.startFrames == 1);

    // Starts from the level the heater reports, and groups quick clicks.
    CHECK(r.session.RequestAdjust(1, r.now));
    CHECK(r.session.RequestAdjust(1, r.now + 100));
    CHECK(!r.session.Urgent(r.now + 500) && r.session.Urgent(r.now + 1200));
    CHECK(r.session.Settling(r.now + 500) && !r.session.Settling(r.now + 1200));
    CHECK(r.session.Unsent());
    r.Visit();
    CHECK(r.sim.level == 5 && r.valueFrames == 1 && !r.session.Busy());

    for (int i = 0; i < 20; ++i) r.session.RequestAdjust(1, r.now);
    CHECK(r.session.DisplayValue() == 10);
    r.Visit();
    CHECK(r.lastValue == 10 && !r.session.RequestAdjust(1, r.now));

    CHECK(r.session.RequestToggleMode(r.now));
    CHECK(!r.session.RequestAdjust(1, r.now));      // value is ambiguous until confirmed
    r.Visit();
    CHECK(r.session.Last()->mode == RunMode::Temperature);
    for (int i = 0; i < 40; ++i) r.session.RequestAdjust(-1, r.now);
    r.Visit();
    CHECK(r.sim.tempC == 8);

    CHECK(r.session.RequestPower(false, r.now));
    r.Visit();
    CHECK(r.stopFrames == 1 && r.sim.step == 4 && !r.session.Busy());
    r.Visit();
    CHECK(r.sim.state == 0 && r.session.TakeNotice().empty());
}

static void Failures() {
    {   // Start delivered but never answered: one retry, then give up and say so.
        Rig r;
        CHECK(r.session.RequestPower(true, r.now));
        r.answers = false;
        r.Visit(6);
        CHECK(r.startFrames == 2 && !r.session.Busy() && !r.session.TakeNotice().empty());
        CHECK(!r.session.Fresh(r.now) && !r.session.RequestPower(true, r.now));
    }
    {   // Heater out of reach: a waiting start expires and is never sent.
        Rig r;
        CHECK(r.session.RequestPower(true, r.now));
        r.now += Session::kStartExpiresMs;
        r.session.Expire(r.now);
        CHECK(!r.session.Busy() && !r.session.TakeNotice().empty());
        r.Visit(3);
        CHECK(r.startFrames == 0 && r.sim.state == 0);
    }
    {   // Same, if the late visit begins before anything called Expire.
        Rig r;
        r.session.RequestPower(true, r.now);
        CHECK(r.session.BeginVisit(r.now + Session::kStartExpiresMs)[4] == 1);
    }
    {   // A start can be cancelled before it is sent, without sending anything.
        Rig r;
        r.session.RequestPower(true, r.now);
        CHECK(!r.session.PowerWouldTurnOn() && r.session.RequestPower(false, r.now));
        r.Visit(3);
        CHECK(r.startFrames == 0 && r.stopFrames == 0 && r.sim.state == 0);
    }
    {   // After it may have been sent, cancelling sends a real "off".
        Rig r;
        r.session.RequestPower(true, r.now);
        r.answers = false;
        r.Visit();
        r.answers = true;
        CHECK(r.sim.state == 1 && r.session.RequestPower(false, r.now));
        r.Visit(2);
        CHECK(r.stopFrames == 1 && r.sim.state == 0 && !r.session.Busy());
    }
    {   // Turning off overtakes a waiting command, and keeps trying for longer.
        Rig r;
        r.Heat();
        CHECK(r.session.RequestAdjust(1, r.now));
        CHECK(r.session.RequestPower(false, r.now));
        r.reachable = false;
        r.Visit(4);
        CHECK(r.session.Busy() && r.stopFrames == 4);
        r.reachable = true;
        r.Visit(2);
        CHECK(r.valueFrames == 0 && r.sim.state == 0 && !r.session.Busy());
    }
    {   // Stopping the program's monitoring drops commands; an unconfirmed "off" is flagged.
        Rig r;
        r.Heat();
        r.session.RequestPower(false, r.now);
        r.session.Reset();
        CHECK(!r.session.TakeNotice().empty() && !r.session.Busy() && !r.session.Last());
    }
    {   // Wrong passcode: the heater says nothing.
        Rig r;
        r.session.Reset();
        r.session.SetPasscode(1111);
        r.Visit(3);
        CHECK(!r.session.Last() && !r.session.RequestPower(true, r.now));
    }
    {   // Acknowledged but the state never changes: sent once, then reported.
        Rig r;
        r.session.RequestPower(true, r.now);
        int starts = 0;
        for (int i = 0; i < 4; ++i) {
            const auto f = r.session.BeginVisit(r.now += 1000);
            starts += f[4] == 3;
            const auto p = r.sim.StatusPacket(f[4]);  // ignores the request
            r.session.OnPacket(p.data(), p.size(), r.now);
        }
        CHECK(starts == 1 && !r.session.Busy() && !r.session.TakeNotice().empty());
    }
    {   // A fault can be cleared with "off", but not started over.
        Rig r;
        r.sim.state = 2;
        r.sim.fault = 1;
        r.Visit();
        CHECK(!r.session.RequestPower(true, r.now));
        CHECK(r.session.RequestPower(false, r.now));
        r.Visit(2);
        CHECK(r.sim.state == 0);
    }
}

int main() {
    Commands();
    Units();
    Packets();
    NormalUse();
    Failures();
    std::printf(failures ? "%d check(s) failed\n" : "All checks passed\n", failures);
    return failures != 0;
}
