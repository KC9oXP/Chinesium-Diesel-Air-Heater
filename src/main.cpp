// The window: shows what the heater reports and passes button presses to Session.
#include <windows.h>

#include <commctrl.h>
#include <objidl.h>
#include <shellapi.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>

using std::max;  // gdiplus.h expects these when NOMINMAX is set
using std::min;
#include <gdiplus.h>

#include "app_version.h"
#include "ble.h"
#include "resource.h"
#include "session.h"
#include "simulator.h"
#include "storage.h"

using namespace heater;
namespace gp = Gdiplus;

namespace {

constexpr UINT WM_BLE_EVENT = WM_APP + 1;
constexpr UINT_PTR kSecondTimer = 1, kHoldTimer = 2;
constexpr uint64_t kHoldMs = 2200;           // same press-and-hold as the phone app
// Windows usually holds the heater's connection for about 31 s after a visit, and
// the phone app cannot connect while it does. So while the heater is off and no
// command is waiting, visits are spaced out to leave gaps.
constexpr uint64_t kSlowVisitMs = 60000, kSlowHoldMs = 31000;
constexpr uint64_t kFastVisitMs = 3000;      // where Windows lets go at once
constexpr uint64_t kFastHoldMs = 8000;       // the line between the two
// Restarting Bluetooth frees the heater after 4 to 7 s, so it does not pay off when
// Windows is about to let go anyway.
constexpr uint64_t kRestartPaysMs = kSlowHoldMs - 6000;
constexpr uint64_t kNotFoundMs = 50000;      // scanning this long means it is missing
constexpr uint64_t kNoticeMs = 60000;
constexpr int kWidth = 440, kHeight = 664;   // at 100% scaling

enum ButtonId { kPower = 10, kDown, kUp, kMode, kUnits, kConnect, kSettings };

const gp::Color kBack(255, 24, 27, 33), kCard(255, 35, 39, 47), kText(255, 236, 239, 244),
    kDim(255, 154, 163, 178), kLine(255, 62, 68, 80), kDisabled(255, 104, 111, 125),
    kGreen(255, 74, 190, 120),
    kOrange(255, 245, 158, 66), kRed(255, 235, 87, 87), kBlue(255, 88, 156, 245);

struct Device {
    bool randomAddress = false, likely = false;
    int rssi = 0;
    std::wstring name;
};

struct App {
    HWND window = nullptr, findDialog = nullptr;
    std::map<int, HWND> buttons;
    int dpi = 96;
    Settings settings;
    Session session;
    std::unique_ptr<BleLink> ble;
    std::unique_ptr<Simulator> demo;

    bool active = false;       // the user wants a heater connection
    bool visiting = false;
    uint32_t scanId = 0, visitId = 0;
    uint64_t scanStart = 0;    // 0 when not scanning
    uint64_t lastVisit = 0;    // when the last visit ended; 0 if there was none
    bool slowRelease = true;   // Windows holds the connection after a visit
    bool releaseKnown = false; // whether slowRelease was measured yet
    bool restarting = false;   // the PC's Bluetooth is being turned off and on
    bool restarted = false;    // it was, since the last visit
    bool restartBroken = false;  // it failed, so it is not tried again
    int failures = 0;          // visits in a row without a valid answer
    std::wstring linkError;
    std::wstring notice;
    uint64_t noticeUntil = 0;

    uint64_t holdStart = 0;
    bool holdFired = false;

    std::map<uint64_t, Device> found;
    std::wstring lastPacket;
} app;

uint64_t Now() { return GetTickCount64(); }
int Px(float dip) { return static_cast<int>(dip * app.dpi / 96.0f + 0.5f); }

void ShowNotice(const std::wstring& text) {
    if (text.empty()) return;
    Log(L"Notice: " + text);
    app.notice = text;
    app.noticeUntil = Now() + kNoticeMs;
}

// ---------------------------------------------------------------- connection

void StopScanning() {
    app.ble->StopScan();
    app.scanStart = 0;
}

void Stop() {
    StopScanning();
    app.ble->ForgetVisit();
    app.demo.reset();
    app.session.Reset();
    ShowNotice(app.session.TakeNotice());
    app.active = app.visiting = false;
    app.lastVisit = 0;
    app.restarted = false;
    app.failures = 0;
    app.linkError.clear();
    app.lastPacket.clear();
}

void Start() {
    app.active = app.settings.address != 0;
    if (app.active) Log(L"Watching " + app.settings.name + L" " + FormatAddress(app.settings.address));
}

void StartDemo() {
    Stop();
    app.demo = std::make_unique<Simulator>();
    app.demo->passcode = app.settings.passcode;
    app.active = true;
}

void Receive(const std::vector<uint8_t>& data) {
    const bool valid = app.session.OnPacket(data.data(), data.size(), Now());
    app.failures = valid ? 0 : app.failures + 1;
    if (valid) app.linkError.clear();
    if (app.demo) return;
    const std::wstring hex = Hex(data.data(), data.size());
    if (hex != app.lastPacket) Log((valid ? L"RX " : L"RX (not understood) ") + hex);
    app.lastPacket = hex;
}

// True while the heater is on or a command is waiting: visit as often as possible.
bool WantsQuickUpdates(uint64_t now) {
    const auto& s = app.session.Last();
    return app.session.Urgent(now) || (s && s->state == RunState::On);
}

bool VisitDue(uint64_t now) {
    if (!app.lastVisit || !app.releaseKnown || WantsQuickUpdates(now)) return true;
    return now - app.lastVisit >= (app.slowRelease ? kSlowVisitMs : kFastVisitMs);
}

// The heater is advertising, so nothing is connected to it: go.
void BeginVisit() {
    const uint64_t now = Now();
    // How soon it reappeared tells how long Windows held on, but only if the
    // scan was already running at the time.
    if (app.lastVisit && !app.restarted) {
        if (app.scanStart - app.lastVisit < kFastHoldMs) {
            app.slowRelease = now - app.lastVisit >= kFastHoldMs;
            app.releaseKnown = true;
        }
    }
    app.restarted = false;
    StopScanning();
    const CommandFrame frame = app.session.BeginVisit(now);
    app.visitId = app.ble->Visit(app.settings.address, app.settings.randomAddress, frame);
    app.visiting = true;
    if (frame[4] != static_cast<uint8_t>(Command::Poll)) {
        // The passcode bytes, and the checksum that would reveal them, stay out.
        Log(L"TX AA 55 ** ** " + Hex(frame.data() + 4, 3) + L" **");
    }
}

// A command is waiting for Windows to let go of the heater, and the user allows
// restarting Bluetooth to speed that up.
bool RestartHelps(uint64_t now) {
    return app.settings.fastCommands && !app.restartBroken && !app.restarted && app.slowRelease &&
           app.session.Unsent() && app.lastVisit && now - app.lastVisit < kRestartPaysMs;
}

// Starts whatever the connection needs next.
void Advance() {
    const uint64_t now = Now();
    if (!app.active || app.demo || app.visiting || app.restarting) return;
    if (RestartHelps(now)) {
        Log(L"Restarting Bluetooth");
        StopScanning();
        app.restarting = true;
        app.ble->RestartRadio();
    } else if (!app.scanStart && !app.ble->Busy() && VisitDue(now)) {
        app.scanStart = now;
        app.scanId = app.ble->StartScan();
    }
}

void EverySecond() {
    const uint64_t now = Now();
    app.session.Expire(now);
    if (app.demo) {
        app.demo->AdvanceOneSecond();
        const CommandFrame frame = app.session.BeginVisit(now);
        if (auto reply = app.demo->Handle(frame.data(), frame.size())) Receive(*reply);
        else app.session.OnNoAnswer();
    }
    Advance();
    ShowNotice(app.session.TakeNotice());
    if (now >= app.noticeUntil) app.notice.clear();
}

// ---------------------------------------------------------------- dialogs

void RefillList(HWND dialog) {
    HWND list = GetDlgItem(dialog, IDC_LIST);
    const bool all = IsDlgButtonChecked(dialog, IDC_SHOW_ALL) == BST_CHECKED;
    const LRESULT selected = SendMessageW(list, LB_GETCURSEL, 0, 0);
    uint64_t keep = 0;
    auto addressAt = [list](LRESULT i) {
        return std::wcstoull([&] {
            std::wstring s(static_cast<size_t>(SendMessageW(list, LB_GETTEXTLEN, i, 0)) + 1, 0);
            SendMessageW(list, LB_GETTEXT, i, reinterpret_cast<LPARAM>(s.data()));
            std::wstring digits;
            for (wchar_t c : s.substr(0, 17)) if (c != L':') digits += c;
            return digits;
        }().c_str(), nullptr, 16);
    };
    if (selected != LB_ERR) keep = addressAt(selected);

    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    const LRESULT top = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    int likely = 0;
    for (const auto& [address, d] : app.found) {
        likely += d.likely;
        if (!d.likely && !all) continue;
        const std::wstring row = FormatAddress(address) + L"   " +
                                 (d.name.empty() ? L"(no name)" : d.name) + L"   " +
                                 std::to_wstring(d.rssi) + L" dBm";
        const LRESULT i = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
        if (address == keep) SendMessageW(list, LB_SETCURSEL, i, 0);
    }
    SendMessageW(list, LB_SETTOPINDEX, top, 0);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    EnableWindow(GetDlgItem(dialog, IDOK), SendMessageW(list, LB_GETCURSEL, 0, 0) != LB_ERR);
    SetDlgItemTextW(dialog, IDC_FIND_STATUS,
                    likely ? L"Choose your heater."
                           : L"Searching... Turn the heater's power on and close the phone app, "
                             L"because only one device can connect at a time.");
}

INT_PTR CALLBACK FindProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
        case WM_INITDIALOG:
            app.findDialog = dialog;
            app.found.clear();
            app.scanId = app.ble->StartScan();
            RefillList(dialog);
            SetTimer(dialog, 1, 1000, nullptr);
            return TRUE;
        case WM_TIMER:
            RefillList(dialog);
            return TRUE;
        case WM_BLE_EVENT:  // the scan failed; lp is the message
            KillTimer(dialog, 1);
            SetDlgItemTextW(dialog, IDC_FIND_STATUS, reinterpret_cast<const wchar_t*>(lp));
            return TRUE;
        case WM_DESTROY:
            app.findDialog = nullptr;
            app.ble->StopScan();
            return TRUE;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_SHOW_ALL: RefillList(dialog); return TRUE;
                case IDC_DEMO: EndDialog(dialog, IDC_DEMO); return TRUE;
                case IDCANCEL: EndDialog(dialog, IDCANCEL); return TRUE;
                case IDC_LIST:
                    if (HIWORD(wp) == LBN_SELCHANGE) EnableWindow(GetDlgItem(dialog, IDOK), TRUE);
                    if (HIWORD(wp) != LBN_DBLCLK) return TRUE;
                    [[fallthrough]];
                case IDOK: {
                    HWND list = GetDlgItem(dialog, IDC_LIST);
                    const LRESULT i = SendMessageW(list, LB_GETCURSEL, 0, 0);
                    if (i == LB_ERR) return TRUE;
                    std::wstring row(static_cast<size_t>(SendMessageW(list, LB_GETTEXTLEN, i, 0)) + 1, 0);
                    SendMessageW(list, LB_GETTEXT, i, reinterpret_cast<LPARAM>(row.data()));
                    for (const auto& [address, d] : app.found) {
                        if (row.compare(0, 17, FormatAddress(address)) != 0) continue;
                        app.settings.address = address;
                        app.settings.randomAddress = d.randomAddress;
                        app.settings.name = d.name;
                        EndDialog(dialog, IDOK);
                        break;
                    }
                    return TRUE;
                }
            }
    }
    return FALSE;
}

INT_PTR CALLBACK SettingsProc(HWND dialog, UINT message, WPARAM wp, LPARAM) {
    switch (message) {
        case WM_INITDIALOG: {
            wchar_t code[8];
            wsprintfW(code, L"%04d", app.settings.passcode);
            SetDlgItemTextW(dialog, IDC_PASSCODE, code);
            SendDlgItemMessageW(dialog, IDC_PASSCODE, EM_LIMITTEXT, 4, 0);
            CheckDlgButton(dialog, IDC_AUTO, app.settings.autoConnect ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(dialog, IDC_FAST, app.settings.fastCommands ? BST_CHECKED : BST_UNCHECKED);
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_OPEN_LOG:
                    ShellExecuteW(dialog, L"open", LogFolder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    return TRUE;
                case IDOK: {
                    BOOL ok = FALSE;
                    const UINT code = GetDlgItemInt(dialog, IDC_PASSCODE, &ok, FALSE);
                    if (!ok || code > static_cast<UINT>(kPasscodeMax)) {
                        MessageBoxW(dialog, L"Enter a passcode of up to 4 digits.", L"Settings", MB_ICONWARNING);
                        return TRUE;
                    }
                    app.settings.passcode = static_cast<int>(code);
                    app.settings.autoConnect = IsDlgButtonChecked(dialog, IDC_AUTO) == BST_CHECKED;
                    app.settings.fastCommands = IsDlgButtonChecked(dialog, IDC_FAST) == BST_CHECKED;
                    app.restartBroken = false;
                    app.session.SetPasscode(app.settings.passcode);
                    if (app.demo) app.demo->passcode = app.settings.passcode;
                    if (!app.settings.Save())
                        MessageBoxW(dialog, L"The settings could not be saved. They apply until you close the program.",
                                    L"Settings", MB_ICONWARNING);
                    EndDialog(dialog, IDOK);
                    return TRUE;
                }
                case IDCANCEL: EndDialog(dialog, IDCANCEL); return TRUE;
            }
    }
    return FALSE;
}

void ConnectButton() {
    if (app.active) {
        if (app.session.Busy() &&
            MessageBoxW(app.window, L"The heater has not confirmed the last command yet. Disconnect anyway?",
                        L"Heater Control", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
            return;
        Log(L"Disconnected by user");
        Stop();
        return;
    }
    const INT_PTR result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FIND),
                                           app.window, FindProc, 0);
    if (result == IDC_DEMO) StartDemo();
    if (result == IDOK) {
        app.settings.Save();
        Start();
    }
}

void OnBleEvent(const BleEvent& e) {
    switch (e.kind) {
        case BleEvent::Kind::Found: {
            if (e.session != app.scanId) return;
            if (app.scanStart) {
                if (e.address != app.settings.address) return;
                if (app.session.Settling(Now())) return;  // it keeps advertising
                app.settings.randomAddress = e.randomAddress;
                BeginVisit();
                return;
            }
            Device& d = app.found[e.address];
            d.randomAddress = e.randomAddress;
            d.rssi = e.rssi;
            if (!e.text.empty()) d.name = e.text;  // later packets may leave the name out
            // The phone app lists only devices with "BYD" in their name.
            d.likely |= e.offersHeaterService || d.name.find(L"BYD") != std::wstring::npos;
            return;
        }
        case BleEvent::Kind::ScanFailed:
            if (e.session != app.scanId) return;
            if (app.findDialog) {
                SendMessageW(app.findDialog, WM_BLE_EVENT, 0, reinterpret_cast<LPARAM>(e.text.c_str()));
            } else if (app.scanStart) {
                if (e.text != app.linkError) Log(e.text);
                app.linkError = e.text;
                StopScanning();  // tried again on the next tick
            }
            return;
        case BleEvent::Kind::VisitDone:
            if (e.session != app.visitId || !app.visiting) return;
            app.visiting = false;
            app.lastVisit = Now();
            if (!e.data.empty()) {
                Receive(e.data);
            } else {
                Log(L"Visit failed: " + e.text);
                app.linkError = e.text;
                ++app.failures;
                app.session.OnNoAnswer();
            }
            ShowNotice(app.session.TakeNotice());
            Advance();
            return;
        case BleEvent::Kind::RestartDone:
            app.restarting = false;
            if (e.text.empty()) {
                Log(L"Bluetooth restarted");
                app.restarted = true;
            } else {
                app.restartBroken = true;
                ShowNotice(e.text);
            }
            Advance();
            return;
    }
}

// ---------------------------------------------------------------- drawing

std::wstring Degrees(int celsius) {
    return app.settings.fahrenheit ? std::to_wstring(ToFahrenheit(celsius)) + L" \u00B0F"
                                   : std::to_wstring(celsius) + L" \u00B0C";
}

std::wstring Seconds(uint64_t ms) { return std::to_wstring(ms / 1000) + L" s"; }

bool Missing(uint64_t now) { return app.scanStart && now - app.scanStart >= kNotFoundMs; }

// The explanation under the readings. Command problems come first.
std::wstring DetailText() {
    if (!app.notice.empty()) return app.notice;
    const uint64_t now = Now();
    if (!app.active || app.demo) return L"";
    if (Missing(now))
        return L"The heater cannot be found. Check that it has power and is in range, and close the phone app.";
    if (app.failures >= 2)
        return app.linkError + L" Check the passcode in Settings, and close the phone app.";
    if (app.restarting) return L"Restarting this PC's Bluetooth to reach the heater sooner...";
    if (app.session.Busy() && !app.visiting && app.restarted)
        return L"Sending as soon as the heater is found...";
    if (app.session.Busy() && !app.visiting && app.slowRelease && app.lastVisit) {
        const uint64_t since = now - app.lastVisit;
        const std::wstring what = app.session.Acknowledged() ? L"Checking the result" : L"Sending";
        return since < kSlowHoldMs ? what + L" in about " + Seconds(kSlowHoldMs - since + 999) +
                                         L", when Windows frees the connection."
                                   : what + L" as soon as the heater is found...";
    }
    return app.failures || !app.session.Last() ? app.linkError : L"";
}

std::wstring LinkText() {
    if (app.demo) return L"DEMO: not connected to a real heater";
    if (!app.active) return L"Not connected";
    const uint64_t now = Now();
    const std::wstring name = app.settings.name.empty() ? L"heater" : app.settings.name;
    if (app.session.Last()) return name + L"\nUpdated " + Seconds(app.session.StatusAgeMs(now)) + L" ago";
    return (app.visiting ? L"Contacting " : L"Looking for ") + name + L"...";
}

struct Painter {
    gp::Graphics g;
    explicit Painter(HDC dc) : g(dc) {
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform(app.dpi / 96.0f, app.dpi / 96.0f);
    }
    void Round(gp::RectF r, float radius, const gp::Color& color) {
        gp::GraphicsPath p;
        const float d = radius * 2;
        p.AddArc(r.X, r.Y, d, d, 180, 90);
        p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
        p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
        p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
        p.CloseFigure();
        gp::SolidBrush b(color);
        g.FillPath(&b, &p);
    }
    void Text(const std::wstring& s, gp::RectF r, float size, const gp::Color& color,
              gp::StringAlignment align = gp::StringAlignmentCenter, bool bold = false) {
        // Units are pixels because the transform already applies the scaling.
        gp::FontFamily segoe(L"Segoe UI");
        const gp::FontFamily* family = segoe.IsAvailable() ? &segoe : gp::FontFamily::GenericSansSerif();
        gp::Font font(family, size, bold ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel);
        gp::StringFormat f;
        f.SetAlignment(align);
        f.SetLineAlignment(gp::StringAlignmentCenter);
        f.SetTrimming(gp::StringTrimmingEllipsisCharacter);
        gp::SolidBrush b(color);
        g.DrawString(s.c_str(), -1, &font, r, &f, &b);
    }
};

void PaintWindow(HDC dc) {
    Painter p(dc);
    p.g.Clear(kBack);
    const uint64_t now = Now();
    const auto& s = app.session.Last();
    const bool fresh = app.session.Fresh(now);
    const bool on = s && s->state == RunState::On;
    const bool fault = s && s->state == RunState::Fault;
    const gp::Color value = fresh ? kText : kDim;

    const gp::Color dot = app.demo ? kBlue : fresh ? kGreen : app.active ? kOrange : kDim;
    gp::SolidBrush dotBrush(dot);
    p.g.FillEllipse(&dotBrush, 16.0f, 23.0f, 10.0f, 10.0f);
    p.Text(LinkText(), {34, 6, 208, 46}, 12, kText, gp::StringAlignmentNear);

    p.Round({16, 60, 408, 352}, 12, kCard);
    std::wstring state = L"--";
    gp::Color stateColor = kDim;
    if (app.session.Busy()) {
        state = app.session.PendingText();
        stateColor = kOrange;
    } else if (fault) {
        state = L"E" + std::to_wstring(s->faultDisplay) + L"  " + FaultText(s->faultIndex);
        stateColor = kRed;
    } else if (on) {
        state = StepText(s->step);
        stateColor = fresh ? kOrange : kDim;
    } else if (s) {
        state = L"Standby";
        stateColor = value;
    }
    p.Text(state, {24, 70, 392, 36}, 22, stateColor, gp::StringAlignmentCenter, true);

    std::wstring setting = L"--", caption = L"Setting";
    if (on) {
        const int n = app.session.DisplayValue();
        const bool level = s->mode == RunMode::Level;
        setting = level ? std::to_wstring(n) : Degrees(n);
        caption = level ? L"Heat level" : L"Target temperature";
    }
    p.Text(setting, {24, 108, 392, 66}, 50, value, gp::StringAlignmentCenter, true);
    p.Text(caption, {24, 172, 392, 20}, 13, kDim);

    const int lit = on ? (s->mode == RunMode::Level ? app.session.DisplayValue() : s->activeLevel) : 0;
    for (int i = 0; i < 10; ++i) {
        const gp::Color c = i >= lit ? kLine : i < 3 ? kGreen : i < 8 ? kOrange : kRed;
        p.Round({32 + i * 37.8f, 202, 33, 14}, 4, fresh || i >= lit ? c : kDim);
    }

    auto tile = [&](int col, int row, const wchar_t* label, const std::wstring& text) {
        const gp::RectF r(28 + col * 196.0f, 232 + row * 62.0f, 188, 54);
        p.Round(r, 8, kBack);
        p.Text(label, {r.X, r.Y + 5, r.Width, 18}, 12, kDim);
        p.Text(text, {r.X, r.Y + 22, r.Width, 28}, 20, value, gp::StringAlignmentCenter, true);
    };
    wchar_t volts[16] = L"--";
    if (s) std::swprintf(volts, 16, L"%.1f V", s->supplyVolts);
    tile(0, 0, L"Room", s ? Degrees(s->roomTempC) : L"--");
    tile(1, 0, L"Heater shell", s ? Degrees(s->shellTempC) : L"--");
    tile(0, 1, L"Supply voltage", volts);
    tile(1, 1, L"Altitude", s ? std::to_wstring(s->altitudeM) + L" m" : L"--");
    p.Text(DetailText(), {24, 358, 392, 48}, 12.5f, kOrange);

    p.Text(L"Carbon monoxide kills. Never run the heater in a closed space, vent its exhaust "
           L"outside, and keep a CO alarm nearby. Do not rely on this program to turn it off.",
           {20, 608, 400, 50}, 12, kDim);
}

void DrawButton(const DRAWITEMSTRUCT& d) {
    const int w = d.rcItem.right, h = d.rcItem.bottom;
    HDC mem = CreateCompatibleDC(d.hDC);
    HBITMAP bitmap = CreateCompatibleBitmap(d.hDC, w, h);
    HGDIOBJ old = SelectObject(mem, bitmap);
    {
        Painter p(mem);
        p.g.Clear(kBack);
        const float fw = w * 96.0f / app.dpi, fh = h * 96.0f / app.dpi;
        const bool enabled = !(d.itemState & ODS_DISABLED);
        const bool pushed = d.itemState & ODS_SELECTED;
        wchar_t text[64];
        GetWindowTextW(d.hwndItem, text, 64);
        const gp::Color ink = enabled ? kText : kDisabled;

        if (d.CtlID == kPower) {
            const auto& s = app.session.Last();
            const bool running = s && !app.session.PowerWouldTurnOn();
            const gp::Color accent = !enabled ? kLine : running ? kRed : kGreen;
            gp::SolidBrush face(kCard);
            const float size = 104, x = (fw - size) / 2, y = 4;
            p.g.FillEllipse(&face, x, y, size, size);
            gp::Pen ring(kLine, 5), progress(accent, 5), icon(accent, 6);
            icon.SetStartCap(gp::LineCapRound);
            icon.SetEndCap(gp::LineCapRound);
            p.g.DrawEllipse(&ring, x + 3, y + 3, size - 6, size - 6);
            if (app.holdStart && !app.holdFired) {
                const float part = min(1.0f, static_cast<float>(Now() - app.holdStart) / kHoldMs);
                p.g.DrawArc(&progress, x + 3, y + 3, size - 6, size - 6, -90, 360 * part);
            }
            p.g.DrawArc(&icon, x + 33, y + 33, 38.0f, 38.0f, -60.0f, 300.0f);
            p.g.DrawLine(&icon, x + 52, y + 26, x + 52, y + 48);
            p.Text(text, {0, 112, fw, 20}, 13, ink);
        } else if (d.CtlID == kUnits) {
            const bool f = app.settings.fahrenheit;
            const float half = (fw - 8) / 2;
            p.Round({1, 1, fw - 2, fh - 2}, 8, kCard);
            p.Round({f ? 4 + half : 4, 4, half, fh - 8}, 6, pushed ? kDisabled : kLine);
            p.Text(L"\u00B0C", {4, 0, half, fh}, 14, f ? kDim : kText, gp::StringAlignmentCenter, !f);
            p.Text(L"\u00B0F", {4 + half, 0, half, fh}, 14, f ? kText : kDim, gp::StringAlignmentCenter, f);
        } else {
            p.Round({1, 1, fw - 2, fh - 2}, 8, pushed ? kLine : kCard);
            const bool symbol = d.CtlID == kDown || d.CtlID == kUp;
            if (symbol) {
                gp::Pen pen(ink, 4);
                p.g.DrawLine(&pen, fw / 2 - 12, fh / 2, fw / 2 + 12, fh / 2);
                if (d.CtlID == kUp) p.g.DrawLine(&pen, fw / 2, fh / 2 - 12, fw / 2, fh / 2 + 12);
            } else {
                p.Text(text, {0, 0, fw, fh}, 13, ink);
            }
        }
        if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
            gp::Pen focus(kBlue, 2);
            p.g.DrawRectangle(&focus, 1.0f, 1.0f, fw - 3, fh - 3);
        }
    }
    BitBlt(d.hDC, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bitmap);
    DeleteDC(mem);
}

void SetButton(int id, bool enabled, const std::wstring& text) {
    HWND b = app.buttons[id];
    wchar_t current[64];
    GetWindowTextW(b, current, 64);
    if (text != current) SetWindowTextW(b, text.c_str());
    if (!!IsWindowEnabled(b) != enabled) {
        // Not to another button: a space bar still held down would then press it.
        if (!enabled && GetFocus() == b) SetFocus(app.window);
        EnableWindow(b, enabled);
    }
}

void Refresh() {
    const uint64_t now = Now();
    const auto& s = app.session.Last();
    SetButton(kPower, app.session.CanPower(now),
              !s || app.session.PowerWouldTurnOn() ? L"Hold to turn on"
              : s->state == RunState::Off          ? L"Hold to cancel"
              : s->state == RunState::On           ? L"Hold to turn off"
                                                   : L"Hold to clear the fault");
    SetButton(kDown, app.session.CanAdjust(now), L"Lower");
    SetButton(kUp, app.session.CanAdjust(now), L"Raise");
    SetButton(kMode, app.session.CanControl(now),
              s && s->mode == RunMode::Temperature ? L"Switch to level mode"
                                                   : L"Switch to temperature mode");
    SetButton(kUnits, true, app.settings.fahrenheit ? L"Show Celsius" : L"Show Fahrenheit");
    SetButton(kConnect, true, app.active ? L"Disconnect" : L"Find heater");
    SetButton(kSettings, true, L"Settings");
    RedrawWindow(app.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// ---------------------------------------------------------------- window

void Layout() {
    auto place = [](int id, float x, float y, float w, float h) {
        SetWindowPos(app.buttons[id], nullptr, Px(x), Px(y), Px(w), Px(h), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    place(kConnect, 246, 14, 96, 30);
    place(kSettings, 348, 14, 76, 30);
    place(kDown, 28, 448, 76, 60);
    place(kPower, 138, 420, 164, 134);
    place(kUp, 336, 448, 76, 60);
    place(kMode, 28, 562, 270, 36);
    place(kUnits, 312, 562, 100, 36);
}

// Watches the power button's pressed state, which covers both mouse and space bar.
void TrackHold() {
    HWND b = app.buttons[kPower];
    const bool pressed = (SendMessageW(b, BM_GETSTATE, 0, 0) & BST_PUSHED) && IsWindowEnabled(b);
    if (!pressed) {
        if (app.holdStart) InvalidateRect(b, nullptr, FALSE);
        app.holdStart = 0;
        app.holdFired = false;
        return;
    }
    if (app.holdFired) return;
    if (!app.holdStart) app.holdStart = Now();
    if (Now() - app.holdStart >= kHoldMs) {
        app.holdFired = true;  // needs a release before it can fire again
        app.session.RequestPower(app.session.PowerWouldTurnOn(), Now());
        Advance();
        Refresh();
    }
    InvalidateRect(b, nullptr, FALSE);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
        case WM_CREATE: {
            app.window = window;
            app.dpi = static_cast<int>(GetDpiForWindow(window));
            for (int id : {kConnect, kSettings, kDown, kPower, kUp, kMode, kUnits})
                app.buttons[id] = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                  0, 0, 0, 0, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                                  GetModuleHandleW(nullptr), nullptr);
            Layout();
            SetTimer(window, kSecondTimer, 1000, nullptr);
            SetTimer(window, kHoldTimer, 40, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wp == kHoldTimer) {
                TrackHold();
            } else {
                EverySecond();
                Refresh();
            }
            return 0;
        case WM_BLE_EVENT: {
            std::unique_ptr<BleEvent> e(reinterpret_cast<BleEvent*>(lp));
            OnBleEvent(*e);
            if (e->kind != BleEvent::Kind::Found) Refresh();
            return 0;
        }
        case WM_COMMAND:
            // Owner-drawn buttons report a quick second click separately.
            if (HIWORD(wp) != BN_CLICKED && HIWORD(wp) != BN_DOUBLECLICKED) return 0;
            switch (LOWORD(wp)) {
                case kDown: app.session.RequestAdjust(-1, Now()); break;
                case kUp: app.session.RequestAdjust(1, Now()); break;
                case kMode: app.session.RequestToggleMode(Now()); break;
                case kUnits:
                    app.settings.fahrenheit = !app.settings.fahrenheit;
                    app.settings.Save();
                    break;
                case kConnect: ConnectButton(); break;
                case kSettings:
                    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SETTINGS), window, SettingsProc, 0);
                    break;
            }
            Advance();
            Refresh();
            return 0;
        case WM_DRAWITEM: DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(window, &ps);
            RECT r;
            GetClientRect(window, &r);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bitmap = CreateCompatibleBitmap(dc, r.right, r.bottom);
            HGDIOBJ old = SelectObject(mem, bitmap);
            PaintWindow(mem);
            BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bitmap);
            DeleteDC(mem);
            EndPaint(window, &ps);
            return 0;
        }
        case WM_DPICHANGED: {
            app.dpi = HIWORD(wp);
            const RECT& r = *reinterpret_cast<RECT*>(lp);
            SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            return 0;
        }
        case WM_CLOSE: {
            const auto& s = app.session.Last();
            if (!app.demo && app.session.Busy() &&
                MessageBoxW(window, L"The heater has not confirmed the last command yet. Close anyway?",
                            L"Heater Control", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
                return 0;
            if (!app.demo && s && s->state == RunState::On &&
                MessageBoxW(window, L"The heater is still on, and closing this program does not turn it off.\n\nClose anyway?",
                            L"Heater Control", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
                return 0;
            DestroyWindow(window);
            return 0;
        }
        case WM_DESTROY:
            app.ble->StopScan();
            app.ble->ForgetVisit();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CO_MTA_USAGE_COOKIE cookie;  // lets Bluetooth work run off the UI thread
    CoIncrementMTAUsage(&cookie);
    gp::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    gp::GdiplusStartup(&token, &input, nullptr);

    app.settings.Load();
    app.session.SetPasscode(app.settings.passcode);
    app.ble = std::make_unique<BleLink>([](BleEvent e) {
        auto* copy = new BleEvent(std::move(e));
        if (!PostMessageW(app.window, WM_BLE_EVENT, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
    });

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"HeaterControl";
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"Heater Control", style, CW_USEDEFAULT,
                                  CW_USEDEFAULT, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    RECT r{0, 0, Px(kWidth), Px(kHeight)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, static_cast<UINT>(app.dpi));
    SetWindowPos(window, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);

    Log(L"Started " APP_VERSION_W);
    app.ble->RepairRadio();
    if (std::wstring(commandLine).find(L"--demo") != std::wstring::npos) StartDemo();
    else if (app.settings.autoConnect) Start();
    Refresh();
    ShowWindow(window, show);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(window, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    app.ble.reset();
    // Bluetooth work may still be finishing on other threads, so skip static teardown.
    ExitProcess(0);
}
