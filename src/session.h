// Decides what to ask the heater on each visit, and tracks whether commands took
// effect. Knows nothing about Bluetooth or windows.
//
// A "visit" is one short connection: one frame out, one status packet back. See
// docs/PROTOCOL.md for why the program does not stay connected.
#pragma once
#include <cstdint>
#include <optional>
#include <string>

#include "protocol.h"

namespace heater {

class Session {
public:
    static constexpr uint64_t kFreshMs = 150000;    // controls lock after this
    static constexpr uint64_t kDebounceMs = 1000;   // groups quick +/- clicks
    // A start that could not be delivered in this time is dropped, so the heater
    // cannot light long after the button was pressed.
    static constexpr uint64_t kStartExpiresMs = 90000;

    void SetPasscode(int passcode) { passcode_ = passcode; }

    // Forgets the status and any waiting command.
    void Reset();

    // The frame for a visit that is starting now.
    CommandFrame BeginVisit(uint64_t now);
    // The visit's answer. Returns false when it is not a valid status.
    bool OnPacket(const uint8_t* data, size_t size, uint64_t now);
    // The visit ended without a valid answer.
    void OnNoAnswer();

    // Drops a start command that waited too long. Call regularly.
    void Expire(uint64_t now);
    // True when a visit should happen as soon as possible.
    bool Urgent(uint64_t now) const;
    // The user may still be clicking +/-, so a visit now would miss the final value.
    bool Settling(uint64_t now) const { return pending_ && now < pending_->notBefore; }
    // A command has yet to be accepted by the heater.
    bool Unsent() const { return pending_ && !pending_->acknowledged; }

    // Requests return false when they do not apply right now.
    bool RequestPower(bool on, uint64_t now);
    bool RequestToggleMode(uint64_t now);
    bool RequestAdjust(int delta, uint64_t now);

    bool Fresh(uint64_t now) const;
    uint64_t StatusAgeMs(uint64_t now) const { return status_ ? now - statusAt_ : 0; }
    const std::optional<Status>& Last() const { return status_; }

    bool Busy() const { return pending_.has_value(); }
    bool Acknowledged() const { return pending_ && pending_->acknowledged; }
    // What holding the power button does now: true turns on, false turns off.
    bool PowerWouldTurnOn() const;
    bool CanPower(uint64_t now) const;
    bool CanControl(uint64_t now) const;  // mode button
    bool CanAdjust(uint64_t now) const;   // +/- buttons
    // The value to show: what the user just asked for, else what is reported.
    int DisplayValue() const;
    std::wstring PendingText() const;

    // A message for the user about a command that went wrong; cleared on read.
    std::wstring TakeNotice();

private:
    struct Pending {
        Command command;
        uint8_t value;
        uint64_t requestedAt;
        uint64_t notBefore;
        int sent = 0;
        bool acknowledged = false;
        int checks = 0;  // visits since the acknowledgement
        bool IsStart() const { return command == Command::SetPower && value == 1; }
        bool IsStop() const { return command == Command::SetPower && value == 0; }
    };
    static bool Matches(const Pending& p, const Status& s);
    static int MaxSends(const Pending& p);

    int passcode_ = 1234;
    uint64_t statusAt_ = 0;
    std::optional<Status> status_;
    std::optional<Pending> pending_;
    bool commandInVisit_ = false;  // the current visit carries the pending command
    std::wstring notice_;
};

}  // namespace heater
