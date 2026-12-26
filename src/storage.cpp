#include "storage.h"

#include <windows.h>

#include <shlobj.h>

#include <cstdio>
#include <cstdlib>

namespace {

constexpr wchar_t kSection[] = L"heater";
constexpr long kMaxLogBytes = 1024 * 1024;

std::wstring AppFolder(REFKNOWNFOLDERID id) {
    PWSTR base = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &base))) {
        path = std::wstring(base) + L"\\Heater Control";
        CreateDirectoryW(path.c_str(), nullptr);
    }
    CoTaskMemFree(base);
    return path;
}

std::wstring SettingsFile() { return AppFolder(FOLDERID_RoamingAppData) + L"\\settings.ini"; }

std::wstring Read(const std::wstring& file, const wchar_t* key) {
    wchar_t value[256];
    GetPrivateProfileStringW(kSection, key, L"", value, 256, file.c_str());
    return value;
}

}  // namespace

void Settings::Load() {
    const std::wstring file = SettingsFile();
    address = std::wcstoull(Read(file, L"address").c_str(), nullptr, 16);
    randomAddress = Read(file, L"randomAddress") == L"1";
    name = Read(file, L"name");
    const std::wstring code = Read(file, L"passcode");
    const long n = std::wcstol(code.c_str(), nullptr, 10);
    passcode = code.empty() || n < 0 || n > 9999 ? 1234 : static_cast<int>(n);
    autoConnect = Read(file, L"autoConnect") != L"0";
    fahrenheit = Read(file, L"fahrenheit") == L"1";
    fastCommands = Read(file, L"fastCommands") == L"1";
}

bool Settings::Save() const {
    const std::wstring file = SettingsFile();
    // Without a UTF-16 mark Windows would store names in the local code page.
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, "\xFF\xFE", 2, &written, nullptr);
        CloseHandle(h);
    }
    wchar_t hex[20];
    std::swprintf(hex, 20, L"%012llX", static_cast<unsigned long long>(address));
    auto put = [&file](const wchar_t* key, const std::wstring& value) {
        return WritePrivateProfileStringW(kSection, key, value.c_str(), file.c_str()) != 0;
    };
    bool ok = put(L"address", hex);
    ok &= put(L"randomAddress", randomAddress ? L"1" : L"0");
    ok &= put(L"name", name);
    ok &= put(L"passcode", std::to_wstring(passcode));
    ok &= put(L"autoConnect", autoConnect ? L"1" : L"0");
    ok &= put(L"fahrenheit", fahrenheit ? L"1" : L"0");
    ok &= put(L"fastCommands", fastCommands ? L"1" : L"0");
    return ok;
}

void SetBluetoothOffMark(bool on) {
    WritePrivateProfileStringW(kSection, L"bluetoothOff", on ? L"1" : nullptr, SettingsFile().c_str());
}

bool HasBluetoothOffMark() { return Read(SettingsFile(), L"bluetoothOff") == L"1"; }

std::wstring LogFolder() { return AppFolder(FOLDERID_LocalAppData); }

void Log(const std::wstring& line) {
    static const std::wstring path = LogFolder() + L"\\log.txt";
    FILE* f = _wfopen(path.c_str(), L"ab");
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    if (std::ftell(f) > kMaxLogBytes) {
        std::fclose(f);
        MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
        f = _wfopen(path.c_str(), L"ab");
        if (!f) return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[40];
    std::snprintf(stamp, sizeof stamp, "%04d-%02d-%02d %02d:%02d:%02d.%03d  ", t.wYear, t.wMonth,
                  t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    std::string utf8(WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()),
                                         nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), utf8.data(),
                        static_cast<int>(utf8.size()), nullptr, nullptr);
    std::fputs((stamp + utf8 + "\r\n").c_str(), f);
    std::fclose(f);
}

std::wstring Hex(const uint8_t* data, size_t size) {
    std::wstring out;
    wchar_t b[4];
    for (size_t i = 0; i < size; ++i) {
        std::swprintf(b, 4, L"%02X ", data[i]);
        out += b;
    }
    if (!out.empty()) out.pop_back();
    return out;
}
