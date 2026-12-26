#include "session.h"

#include <algorithm>
#include <utility>

namespace heater {

void Session::Reset() {
    if (pending_ && pending_->IsStop())
        notice_ = L"The heater had not confirmed that it was turning off. It may still be running.";
    status_.reset();
    pending_.reset();
    commandInVisit_ = false;
}

bool Session::Matches(const Pending& p, const Status& s) {
    switch (p.command) {
        case Command::SetPower:
            if (p.value) return s.state == RunState::On && s.step != kStepShutdown;
            return s.state == RunState::Off ||
                   (s.state == RunState::On && s.step == kStepShutdown);
        case Command::SetMode: return static_cast<uint8_t>(s.mode) == p.value;
        case Command::SetValue: return s.setValue == p.value;
        case Command::Poll: break;
    }
    return true;
}

int Session::MaxSends(const Pending& p) {
    return p.IsStop() ? 10 : p.IsStart() ? 2 : 3;
}

CommandFrame Session::BeginVisit(uint64_t now) {
    Expire(now);
    commandInVisit_ = pending_ && !pending_->acknowledged && now >= pending_->notBefore;
    if (!commandInVisit_) return BuildCommand(passcode_, Command::Poll, 0);
    ++pending_->sent;
    return BuildCommand(passcode_, pending_->command, pending_->value);
}

bool Session::OnPacket(const uint8_t* data, size_t size, uint64_t now) {
    auto s = ParseStatus(data, size);
    if (!s) {
        OnNoAnswer();
        return false;
    }
    status_ = s;
    statusAt_ = now;
    const bool carried = std::exchange(commandInVisit_, false);
    if (!pending_ || pending_->sent == 0) return true;

    Pending& p = *pending_;
    if (Matches(p, *s)) {
        pending_.reset();
        return true;
    }
    if (carried && s->reply == static_cast<uint8_t>(p.command)) {
        p.acknowledged = true;  // the change may only show on the next visit
    } else if (p.acknowledged && ++p.checks >= 2) {
        notice_ = p.IsStop() ? L"The heater answered, but still reports that it is on. "
                               L"Check it before leaving it."
                             : L"The heater answered, but has not reported the change.";
        pending_.reset();
    } else if (carried && p.sent >= MaxSends(p)) {
        OnNoAnswer();
    }
    return true;
}

void Session::OnNoAnswer() {
    commandInVisit_ = false;
    if (!pending_ || pending_->acknowledged || pending_->sent < MaxSends(*pending_)) return;
    notice_ = pending_->IsStop() ? L"The heater did not confirm that it is turning off. "
                                   L"Use its own control panel."
              : pending_->IsStart()
                  ? L"The heater did not confirm the start. Check whether it is running."
                  : L"The heater did not confirm the last command.";
    pending_.reset();
}

void Session::Expire(uint64_t now) {
    if (!pending_ || !pending_->IsStart() || pending_->acknowledged || commandInVisit_ ||
        now - pending_->requestedAt < kStartExpiresMs)
        return;
    notice_ = pending_->sent ? L"The heater did not confirm the start. Check whether it is running."
                             : L"The heater could not be reached, so the start was cancelled.";
    pending_.reset();
}

bool Session::Urgent(uint64_t now) const {
    return !status_ || (pending_ && now >= pending_->notBefore);
}

bool Session::Fresh(uint64_t now) const { return status_ && now - statusAt_ < kFreshMs; }

bool Session::PowerWouldTurnOn() const {
    return status_ && status_->state == RunState::Off && !(pending_ && pending_->IsStart());
}

bool Session::CanPower(uint64_t now) const {
    if (!Fresh(now)) return false;
    if (!pending_) return true;
    // Turning off must stay possible while another command is waiting.
    return !PowerWouldTurnOn() && !pending_->IsStop();
}

bool Session::CanControl(uint64_t now) const {
    return Fresh(now) && status_->state == RunState::On && !pending_;
}

bool Session::CanAdjust(uint64_t now) const {
    return Fresh(now) && status_->state == RunState::On &&
           (!pending_ || pending_->command == Command::SetValue);
}

bool Session::RequestPower(bool on, uint64_t now) {
    if (!CanPower(now) || on != PowerWouldTurnOn()) return false;
    if (!on && pending_ && pending_->IsStart() && pending_->sent == 0) {
        pending_.reset();  // the start never left this PC
        return true;
    }
    pending_ = Pending{Command::SetPower, static_cast<uint8_t>(on ? 1 : 0), now, now};
    return true;
}

bool Session::RequestToggleMode(uint64_t now) {
    if (!CanControl(now)) return false;
    const RunMode next =
        status_->mode == RunMode::Level ? RunMode::Temperature : RunMode::Level;
    pending_ = Pending{Command::SetMode, static_cast<uint8_t>(next), now, now};
    return true;
}

bool Session::RequestAdjust(int delta, uint64_t now) {
    if (!CanAdjust(now)) return false;
    const bool level = status_->mode == RunMode::Level;
    const int value = std::clamp(DisplayValue() + delta, level ? kLevelMin : kTempMinC,
                                 level ? kLevelMax : kTempMaxC);
    if (value == DisplayValue()) return false;
    pending_ = Pending{Command::SetValue, static_cast<uint8_t>(value), now, now + kDebounceMs};
    return true;
}

int Session::DisplayValue() const {
    if (pending_ && pending_->command == Command::SetValue) return pending_->value;
    return status_ ? status_->setValue : 0;
}

std::wstring Session::PendingText() const {
    if (!pending_) return L"";
    switch (pending_->command) {
        case Command::SetPower: return pending_->value ? L"Starting heater..." : L"Turning off...";
        case Command::SetMode: return L"Changing mode...";
        case Command::SetValue: return L"Changing setting...";
        case Command::Poll: break;
    }
    return L"";
}

std::wstring Session::TakeNotice() { return std::exchange(notice_, {}); }

}  // namespace heater
