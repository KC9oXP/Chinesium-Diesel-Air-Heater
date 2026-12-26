// Saved settings and the diagnostic log, both per Windows user.
#pragma once
#include <cstdint>
#include <string>

struct Settings {
    uint64_t address = 0;  // 0 means no heater chosen yet
    bool randomAddress = false;
    std::wstring name;
    int passcode = 1234;
    bool autoConnect = true;
    bool fahrenheit = false;  // display only
    bool fastCommands = false;  // restart Bluetooth to send a command sooner

    void Load();
    bool Save() const;
};

// Remembers across a crash that this program turned Bluetooth off.
void SetBluetoothOffMark(bool on);
bool HasBluetoothOffMark();

std::wstring LogFolder();
void Log(const std::wstring& line);
std::wstring Hex(const uint8_t* data, size_t size);
