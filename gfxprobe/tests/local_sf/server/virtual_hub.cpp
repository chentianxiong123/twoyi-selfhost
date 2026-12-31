// SPDX-License-Identifier: Apache-2.0
// The guest owns no evdev nodes. Host input reaches InputDispatcher via
// InputBridge; the reader publishes Android's built-in keyboard and its KCM.
#include <InputReader.h>
#include <InputReaderFactory.h>
#include <condition_variable>
#include <mutex>

namespace android {
namespace {
class VirtualHub final : public EventHubInterface {
    static constexpr int keyboard = ReservedInputDeviceId::VIRTUAL_KEYBOARD_ID;
    InputDeviceIdentifier identifier;
    KeyMap keys;
    std::mutex lock;
    std::condition_variable changed;
    bool pendingWake = false;
    bool enabled = true;
    enum class Scan { Remove, Add, Finish, Idle } scan = Scan::Add;

public:
    VirtualHub() {
        identifier.name = "Virtual";
        identifier.uniqueId = "<virtual>";
        identifier.nonce = 0;
        // AOSP generateDescriptor(":0000:0000:uniqueId:<virtual>name:Virtual").
        identifier.descriptor = "a718a782d34bc767f4689c232d64d527998ea7fd";
        LOG_ALWAYS_FATAL_IF(keys.load(identifier, nullptr) != OK || !keys.isComplete() ||
                            keys.keyCharacterMapFile != "/system/usr/keychars/Virtual.kcm",
                            "Missing guest virtual keyboard maps");
        fprintf(stderr, "ContainerInput: virtual-only keyboard=%s layout=%s\n",
                keys.keyCharacterMapFile.c_str(), keys.keyLayoutFile.c_str());
    }

    size_t getEvents(int timeout, RawEvent* out, size_t capacity) override {
        std::unique_lock guard(lock);
        auto ready = [&] { return pendingWake || scan != Scan::Idle; };
        if (timeout < 0) changed.wait(guard, ready);
        else if (timeout > 0) changed.wait_for(guard, std::chrono::milliseconds(timeout), ready);
        pendingWake = false;
        size_t n = 0;
        while (n < capacity && scan != Scan::Idle) {
            auto event = scan == Scan::Remove ? DEVICE_REMOVED :
                         scan == Scan::Add ? DEVICE_ADDED : FINISHED_DEVICE_SCAN;
            out[n++] = {systemTime(SYSTEM_TIME_MONOTONIC), 0,
                        event == FINISHED_DEVICE_SCAN ? 0 : keyboard, event, 0, 0};
            scan = scan == Scan::Remove ? Scan::Add : scan == Scan::Add ? Scan::Finish : Scan::Idle;
        }
        return n;
    }
    void requestReopenDevices() override {
        std::lock_guard guard(lock);
        if (scan != Scan::Add) scan = Scan::Remove;
        changed.notify_one();
    }
    void wake() override {
        std::lock_guard guard(lock);
        pendingWake = true; // also remember wake before the reader enters wait
        changed.notify_one();
    }
    void monitor() override { std::lock_guard guard(lock); }
    void dump(std::string& out) override { out += "VirtualHub: -1 Virtual (no physical devices)\n"; }
    ftl::Flags<InputDeviceClass> getDeviceClasses(int id) const override {
        if (id != keyboard) return {};
        return ftl::Flags<InputDeviceClass>(InputDeviceClass::KEYBOARD) | InputDeviceClass::ALPHAKEY |
               InputDeviceClass::DPAD | InputDeviceClass::VIRTUAL;
    }
    InputDeviceIdentifier getDeviceIdentifier(int) const override { return identifier; }
    int getDeviceControllerNumber(int) const override { return 0; }
    void getConfiguration(int, PropertyMap*) const override {}
    void setExcludedDevices(const std::vector<std::string>&) override {}
    bool isDeviceEnabled(int id) override { return id == keyboard && enabled; }
    status_t enableDevice(int id) override {
        if (id != keyboard) return BAD_VALUE;
        enabled = true;
        return OK;
    }
    status_t disableDevice(int id) override {
        if (id != keyboard) return BAD_VALUE;
        enabled = false;
        return OK;
    }
    const std::shared_ptr<KeyCharacterMap> getKeyCharacterMap(int id) const override {
        return id == keyboard ? keys.keyCharacterMap : nullptr;
    }
    bool setKeyboardLayoutOverlay(int, std::shared_ptr<KeyCharacterMap>) override { return false; }
    status_t mapKey(int id, int scanCode, int usage, int meta, int* code, int* state,
                    uint32_t* flags) const override {
        *state = meta;
        return id == keyboard ? keys.keyLayoutMap->mapKey(scanCode, usage, code, flags) : BAD_VALUE;
    }
    // There are no physical switches, scan codes or held keys to query.
    bool markSupportedKeyCodes(int, size_t, const int*, uint8_t*) const override { return false; }
    bool hasKeyCode(int, int) const override { return false; }
    bool hasScanCode(int, int) const override { return false; }
    int getKeyCodeForKeyLocation(int, int) const override { return AKEYCODE_UNKNOWN; }
    int getScanCodeState(int, int) const override { return AKEY_STATE_UNKNOWN; }
    int getKeyCodeState(int, int) const override { return AKEY_STATE_UNKNOWN; }
    int getSwitchState(int, int) const override { return AKEY_STATE_UNKNOWN; }
    void getVirtualKeyDefinitions(int, std::vector<VirtualKeyDefinition>& out) const override { out.clear(); }
    status_t getAbsoluteAxisInfo(int, int, RawAbsoluteAxisInfo* axis) const override {
        axis->clear();
        return NAME_NOT_FOUND;
    }
    status_t getAbsoluteAxisValue(int, int, int*) const override { return NAME_NOT_FOUND; }
    status_t mapAxis(int, int, AxisInfo*) const override { return NAME_NOT_FOUND; }
    bool hasRelativeAxis(int, int) const override { return false; }
    bool hasInputProperty(int, int) const override { return false; }
    bool hasMscEvent(int, int) const override { return false; }
    std::vector<TouchVideoFrame> getVideoFrames(int) override { return {}; }
    base::Result<std::pair<InputDeviceSensorType, int>> mapSensor(int, int) override {
        return base::Error() << "No sensor";
    }
    void vibrate(int, const VibrationElement&) override {}
    void cancelVibrate(int) override {}
    std::vector<int> getVibratorIds(int) override { return {}; }
    const std::vector<int> getRawBatteryIds(int) override { return {}; }
    std::optional<RawBatteryInfo> getRawBatteryInfo(int, int) override { return {}; }
    std::optional<int> getBatteryCapacity(int, int) const override { return {}; }
    std::optional<int> getBatteryStatus(int, int) const override { return {}; }
    bool hasLed(int, int) const override { return false; }
    void setLedState(int, int, bool) override {}
    const std::vector<int> getRawLightIds(int) override { return {}; }
    std::optional<RawLightInfo> getRawLightInfo(int, int) override { return {}; }
    std::optional<int> getLightBrightness(int, int) override { return {}; }
    void setLightBrightness(int, int, int) override {}
    using Colors = std::unordered_map<LightColor, int>;
    std::optional<Colors> getLightIntensities(int, int) override { return {}; }
    void setLightIntensities(int, int, Colors) override {}
};
} // namespace

std::unique_ptr<InputReaderInterface> createInputReader(
        const sp<InputReaderPolicyInterface>& policy, InputListenerInterface& listener) {
    return std::make_unique<InputReader>(std::make_shared<VirtualHub>(), policy, listener);
}
} // namespace android
