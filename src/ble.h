// Bluetooth LE access to the heater, using Windows' own WinRT API. Work happens on
// background threads; results come back through the callback as events.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct BleEvent {
    enum class Kind { Found, ScanFailed, VisitDone, RestartDone };
    Kind kind;
    // Which scan or visit this belongs to, so late events can be ignored.
    uint32_t session = 0;
    uint64_t address = 0;
    bool randomAddress = false;
    bool offersHeaterService = false;
    int rssi = 0;
    std::wstring text;          // device name, or what went wrong
    std::vector<uint8_t> data;  // the heater's answer; empty if there was none
};

class BleLink {
public:
    // The callback runs on background threads.
    explicit BleLink(std::function<void(BleEvent)> callback);
    ~BleLink();

    uint32_t StartScan();
    void StopScan();

    // One visit: connect, send the frame, wait for one packet, disconnect.
    // Windows gets stuck if a connection to the heater lasts any longer; see
    // docs/PROTOCOL.md. Returns 0 while Busy.
    uint32_t Visit(uint64_t address, bool randomAddress, std::array<uint8_t, 8> frame);
    // The current visit still runs to its end, but its result is ignored.
    void ForgetVisit();

    // An earlier visit is still closing, which can take 30 s after its result.
    bool Busy() const;

    // Turns the PC's Bluetooth off and on, which makes Windows let go of the
    // heater. This interrupts every Bluetooth device. Ends with RestartDone, whose
    // text is empty if it worked. Does nothing while a restart is running.
    void RestartRadio();
    // Turns Bluetooth back on if a crash during a restart left it off.
    void RepairRadio();

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

std::wstring FormatAddress(uint64_t address);
