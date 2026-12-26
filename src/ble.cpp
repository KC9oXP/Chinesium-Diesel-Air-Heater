#include "ble.h"

#include "storage.h"

#include <windows.h>

#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>

#include <atomic>
#include <chrono>
#include <cwchar>
#include <mutex>

using namespace winrt;
using namespace Windows::Devices::Bluetooth;
using namespace Windows::Devices::Bluetooth::Advertisement;
using namespace Windows::Devices::Bluetooth::GenericAttributeProfile;
using namespace Windows::Devices::Radios;
using namespace Windows::Storage::Streams;

using Kind = BleEvent::Kind;
using Props = GattCharacteristicProperties;

namespace {

constexpr guid kService{0x0000ffe0, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb}};
constexpr guid kCharacteristic{0x0000ffe1, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb}};

constexpr auto kReplyTimeout = std::chrono::milliseconds(2000);  // normally takes 0.1 s

std::wstring Describe(GattCommunicationStatus status) {
    switch (status) {
        case GattCommunicationStatus::Unreachable:
            return L"The heater is out of range or already connected to something else.";
        case GattCommunicationStatus::AccessDenied: return L"Windows denied access to the heater's Bluetooth service.";
        case GattCommunicationStatus::ProtocolError: return L"The heater rejected the Bluetooth request.";
        default: return L"Bluetooth communication failed.";
    }
}

std::wstring Describe(const hresult_error& e) {
    wchar_t code[16];
    std::swprintf(code, 16, L"0x%08X", static_cast<unsigned>(e.code().value));
    return std::wstring(e.message()) + L" (" + code + L")";
}

}  // namespace

std::wstring FormatAddress(uint64_t a) {
    wchar_t s[18];
    std::swprintf(s, 18, L"%02X:%02X:%02X:%02X:%02X:%02X", unsigned(a >> 40 & 0xFF),
                  unsigned(a >> 32 & 0xFF), unsigned(a >> 24 & 0xFF), unsigned(a >> 16 & 0xFF),
                  unsigned(a >> 8 & 0xFF), unsigned(a & 0xFF));
    return s;
}

struct BleLink::Impl {
    std::function<void(BleEvent)> callback;
    std::atomic<uint32_t> scanId{0}, visitId{0};
    std::atomic<bool> visiting{false}, restarting{false};
    std::mutex mutex;  // guards watcher
    BluetoothLEAdvertisementWatcher watcher{nullptr};

    void Post(Kind kind, uint32_t id, std::wstring text = {}, std::vector<uint8_t> data = {}) {
        BleEvent e{};
        e.kind = kind;
        e.session = id;
        e.text = std::move(text);
        e.data = std::move(data);
        callback(std::move(e));
    }

    static fire_and_forget VisitAsync(std::shared_ptr<Impl> self, uint32_t id, uint64_t address,
                                      bool randomAddress, std::array<uint8_t, 8> frame);
    static fire_and_forget RestartAsync(std::shared_ptr<Impl> self, bool turnOff);
};

BleLink::BleLink(std::function<void(BleEvent)> callback) : impl_(std::make_shared<Impl>()) {
    impl_->callback = std::move(callback);
}

BleLink::~BleLink() {
    StopScan();
    ForgetVisit();
    // Leaving now could leave the PC's Bluetooth off.
    for (int i = 0; impl_->restarting && i < 200; ++i) Sleep(50);
}

uint32_t BleLink::StartScan() {
    StopScan();
    const uint32_t id = ++impl_->scanId;
    std::weak_ptr<Impl> weak = impl_;
    try {
        BluetoothLEAdvertisementWatcher w;
        w.ScanningMode(BluetoothLEScanningMode::Active);  // names often come in scan responses
        w.Received([weak, id](const auto&, const BluetoothLEAdvertisementReceivedEventArgs& args) {
            auto self = weak.lock();
            if (!self || self->scanId != id) return;
            try {
                BleEvent e{};
                e.kind = Kind::Found;
                e.session = id;
                e.address = args.BluetoothAddress();
                e.randomAddress = args.BluetoothAddressType() == BluetoothAddressType::Random;
                e.rssi = args.RawSignalStrengthInDBm();
                e.text = args.Advertisement().LocalName();
                for (const auto& uuid : args.Advertisement().ServiceUuids())
                    if (uuid == kService) e.offersHeaterService = true;
                self->callback(std::move(e));
            } catch (const hresult_error&) {}
        });
        w.Stopped([weak, id](const auto&, const BluetoothLEAdvertisementWatcherStoppedEventArgs& args) {
            auto self = weak.lock();
            if (!self || self->scanId != id || args.Error() == BluetoothError::Success) return;
            self->Post(Kind::ScanFailed, id,
                       args.Error() == BluetoothError::RadioNotAvailable
                           ? L"Bluetooth is off, or this PC has no Bluetooth LE adapter."
                           : L"Windows stopped the Bluetooth scan.");
        });
        w.Start();
        std::lock_guard lock(impl_->mutex);
        impl_->watcher = w;
    } catch (const hresult_error& e) {
        impl_->Post(Kind::ScanFailed, id, L"Could not start scanning: " + Describe(e));
    }
    return id;
}

void BleLink::StopScan() {
    ++impl_->scanId;
    BluetoothLEAdvertisementWatcher w{nullptr};
    {
        std::lock_guard lock(impl_->mutex);
        std::swap(w, impl_->watcher);
    }
    try { if (w) w.Stop(); } catch (const hresult_error&) {}
}

uint32_t BleLink::Visit(uint64_t address, bool randomAddress, std::array<uint8_t, 8> frame) {
    if (impl_->visiting.exchange(true)) return 0;
    const uint32_t id = ++impl_->visitId;
    Impl::VisitAsync(impl_, id, address, randomAddress, frame);
    return id;
}

bool BleLink::Busy() const { return impl_->visiting; }

void BleLink::ForgetVisit() { ++impl_->visitId; }

fire_and_forget BleLink::Impl::VisitAsync(std::shared_ptr<Impl> self, uint32_t id, uint64_t address,
                                          bool randomAddress, std::array<uint8_t, 8> frame) {
    struct Reply {
        handle arrived{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        std::mutex mutex;
        std::vector<uint8_t> data;
    };
    BluetoothLEDevice dev{nullptr};
    GattDeviceService svc{nullptr};
    GattCharacteristic ch{nullptr};
    std::vector<uint8_t> answer;
    std::wstring error;
    try {
        co_await resume_background();
        // Every step counts: Windows gets stuck about 0.4 s after connecting.
        // Its remembered service list is as good as asking the heater again.
        dev = co_await BluetoothLEDevice::FromBluetoothAddressAsync(
            address, randomAddress ? BluetoothAddressType::Random : BluetoothAddressType::Public);
        if (!dev) throw hresult_error(E_FAIL, L"Windows could not open the heater. Move closer and try again.");

        auto services = co_await dev.GetGattServicesForUuidAsync(kService, BluetoothCacheMode::Cached);
        if (services.Status() != GattCommunicationStatus::Success)
            throw hresult_error(E_FAIL, Describe(services.Status()));
        if (services.Services().Size() == 0)
            throw hresult_error(E_FAIL,
                                L"This device does not have the FFE0 service this program uses. "
                                L"It may be a heater that needs a different app.");
        svc = services.Services().GetAt(0);

        auto found = co_await svc.GetCharacteristicsForUuidAsync(kCharacteristic, BluetoothCacheMode::Cached);
        if (found.Status() != GattCommunicationStatus::Success)
            throw hresult_error(E_FAIL, Describe(found.Status()));
        if (found.Characteristics().Size() == 0)
            throw hresult_error(E_FAIL, L"The heater's FFE1 characteristic is missing.");
        ch = found.Characteristics().GetAt(0);

        auto reply = std::make_shared<Reply>();
        ch.ValueChanged([reply](const auto&, const GattValueChangedEventArgs& args) {
            try {
                auto reader = DataReader::FromBuffer(args.CharacteristicValue());
                std::vector<uint8_t> bytes(reader.UnconsumedBufferLength());
                reader.ReadBytes(bytes);
                std::lock_guard lock(reply->mutex);
                if (!reply->data.empty()) return;
                reply->data = std::move(bytes);
                SetEvent(reply->arrived.get());
            } catch (const hresult_error&) {}
        });
        const auto status = co_await ch.WriteClientCharacteristicConfigurationDescriptorAsync(
            GattClientCharacteristicConfigurationDescriptorValue::Notify);
        if (status != GattCommunicationStatus::Success)
            throw hresult_error(E_FAIL, L"Could not subscribe to the heater's updates. " + Describe(status));

        DataWriter writer;
        writer.WriteBytes(frame);
        // Android picks "without response" whenever the characteristic offers
        // it, so the phone app did too.
        const bool noResponse =
            (ch.CharacteristicProperties() & GattCharacteristicProperties::WriteWithoutResponse) !=
            GattCharacteristicProperties::None;
        // Not awaited: a stuck write would hold this up for 30 s, and the
        // heater's answer is the proof that it arrived.
        const auto write = ch.WriteValueAsync(
            writer.DetachBuffer(),
            noResponse ? GattWriteOption::WriteWithoutResponse : GattWriteOption::WriteWithResponse);
        if (co_await resume_on_signal(reply->arrived.get(), kReplyTimeout)) {
            std::lock_guard lock(reply->mutex);
            answer = reply->data;
        } else {
            error = L"The heater did not answer.";
        }
    } catch (const hresult_error& e) {
        error = e.code() == E_FAIL ? std::wstring(e.message()) : Describe(e);
    }

    if (self->visitId == id) self->Post(Kind::VisitDone, id, error, std::move(answer));
    // Closing both objects is what makes Windows drop the connection. If Windows
    // is stuck, this blocks for up to 30 s, and no new visit starts until then.
    try { if (svc) svc.Close(); } catch (const hresult_error&) {}
    try { if (dev) dev.Close(); } catch (const hresult_error&) {}
    self->visiting = false;
}

void BleLink::RestartRadio() {
    if (!impl_->restarting.exchange(true)) Impl::RestartAsync(impl_, true);
}

void BleLink::RepairRadio() {
    if (HasBluetoothOffMark() && !impl_->restarting.exchange(true)) Impl::RestartAsync(impl_, false);
}

fire_and_forget BleLink::Impl::RestartAsync(std::shared_ptr<Impl> self, bool turnOff) {
    std::wstring error;
    Radio radio{nullptr};
    bool mustTurnOn = !turnOff;
    co_await resume_background();
    try {
        const auto access = co_await Radio::RequestAccessAsync();
        const auto adapter = co_await BluetoothAdapter::GetDefaultAsync();
        if (adapter) radio = co_await adapter.GetRadioAsync();
        if (!radio)
            for (const auto& r : co_await Radio::GetRadiosAsync())
                if (r.Kind() == RadioKind::Bluetooth) radio = r;
        if (access != RadioAccessStatus::Allowed)
            error = L"Windows does not let this program restart Bluetooth.";
        else if (!radio || (turnOff && radio.State() != RadioState::On))
            error = L"Bluetooth is off, or this PC has no Bluetooth LE adapter.";
        if (turnOff && error.empty()) {
            SetBluetoothOffMark(true);
            mustTurnOn = true;
            if (co_await radio.SetStateAsync(RadioState::Off) != RadioAccessStatus::Allowed)
                error = L"Windows did not let this program restart Bluetooth.";
            co_await resume_after(std::chrono::milliseconds(300));
        }
    } catch (const hresult_error& e) {
        error = L"Bluetooth could not be restarted: " + Describe(e);
    }
    // Whatever happened above, do not leave Bluetooth off.
    bool on = !mustTurnOn;
    for (int i = 0; radio && !on && i < 10; ++i) {
        try {
            co_await radio.SetStateAsync(RadioState::On);
            for (int n = 0; n < 10 && radio.State() != RadioState::On; ++n)
                co_await resume_after(std::chrono::milliseconds(50));
            on = radio.State() == RadioState::On;
        } catch (const hresult_error&) {}
        if (!on) co_await resume_after(std::chrono::milliseconds(300));
    }
    if (!on) error = L"Bluetooth could not be turned back on. Turn it on in Windows Settings.";
    else if (mustTurnOn) SetBluetoothOffMark(false);
    self->Post(Kind::RestartDone, 0, error);
    self->restarting = false;
}
