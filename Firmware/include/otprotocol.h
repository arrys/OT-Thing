#pragma once

#include <OpenThermFrame.h>
#include <atomic>
#include <string_view>

namespace OTProtocol {
using Frame = OpenThermFrame;
using Type = OpenThermMessageType;
using ID = OpenThermMessageID;

enum OTMode : int8_t {
    OTMODE_MASTER = 1,
    OTMODE_REPEATER = 2,
    OTMODE_MASTER_SLAVE = 3
};

// Keep a live On until a live Off, even if an earlier upload finishes
// later. A saved bypass (including a failed migration) can always turn it on.
// OTControl serializes writers with the corresponding relay changes.
class Bypass {
    bool requested = false;
    std::atomic<bool> active{true};
public:
    bool enabled() const { return active.load(); }
    bool command(bool on) {
        requested = on;
        return configure(false);
    }
    bool configure(bool saved) {
        const bool next = saved || requested;
        return active.exchange(next) != next;
    }
};

// Both JSON and MQTT use the same link lifetime. A relay change
// invalidates recent traffic without erasing the diagnostic counters.
class Link {
    std::atomic<bool> seen{false};
    std::atomic<uint32_t> lastRx{0};
public:
    void reset() { seen = false; }
    void received(uint32_t now) {
        lastRx = now;
        seen = true;
    }
    bool connected(uint32_t now, bool bypass) const {
        return !bypass && seen && now - lastRx.load() < 5000;
    }
};

struct PortConfig {
    OTMode mode = OTMODE_MASTER_SLAVE;
    bool bypass = true;

    constexpr bool roomPower() const {
        return !bypass && (mode == OTMODE_MASTER_SLAVE || mode == OTMODE_REPEATER);
    }
};

// 2.59 used mode 0 for bypass and a separate room port flag. Retired
// loopback mode and unrecognized configurations must stay in bypass.
constexpr PortConfig portConfig(int mode, bool hasBypass, bool bypass, bool enableSlave) {
    switch (mode) {
        case OTMODE_MASTER:
            return {!hasBypass && enableSlave ? OTMODE_MASTER_SLAVE : OTMODE_MASTER, bypass};
        case OTMODE_REPEATER: return {OTMODE_REPEATER, bypass};
        case OTMODE_MASTER_SLAVE: return {OTMODE_MASTER_SLAVE, bypass};
        default: return {OTMODE_MASTER_SLAVE, true};
    }
}

// Both local controls can stop heating. Room Heat only disables compensation.
template<class Mode>
constexpr bool heatingEnabled(Mode flow, Mode room) {
    return flow != Mode::MODE_OFF && room != Mode::MODE_OFF;
}

struct ApplianceProfile {
    static constexpr const char *blw = "blw-mono-awhp-11-tr";
    bool forceCooling = false;

    constexpr explicit ApplianceProfile(std::string_view name = "default") : forceCooling(name == blw) {}
    constexpr const char *name() const { return forceCooling ? blw : "default"; }
    constexpr bool hasCooling(bool reported) const { return reported || forceCooling; }
};

// A full LittleFS partition must not undo Off at the next boot. Either
// store can veto cooling, so both must be clear before enabling it.
template<class Store>
bool saveCoolingOff(Store &store, bool off) {
    if (off)
        return store.setBlwCoolingOff(true) || store.setBackupCoolingOff(true);
    return store.setBlwCoolingOff(false) && store.setBackupCoolingOff(false);
}

// The BLW profile owns its cooling request. Keep the Default profile's
// configured value separate so switching back restores that setting.
struct CoolingMode {
    ApplianceProfile profile;
    bool enabled = false;

    template<class Store>
    void configure(ApplianceProfile selected, bool defaultOn, Store &store) {
        if (!selected.forceCooling) {
            saveCoolingOff(store, false);
            enabled = defaultOn;
        } else if (!profile.forceCooling) {
            // First selection or boot. A repeated config save must leave
            // the live switch alone, even if persistence previously failed.
            enabled = !store.blwCoolingOff() && !store.backupCoolingOff();
        }
        profile = selected;
    }

    template<class Store>
    bool set(bool on, Store &store) {
        if (profile.forceCooling && !saveCoolingOff(store, !on)) {
            if (!on)
                enabled = false;
            return false;
        }
        enabled = on;
        return true;
    }

    // Keep the selected percentage available for an explicit On, but never
    // transmit a positive ID 7 request while the enable bit is clear.
    constexpr uint8_t demand(uint8_t selected) const { return enabled ? selected : 0; }

    constexpr uint16_t statusOverlay(uint16_t overlay) const {
        // A legacy statusReq must not force ID 0 bit 10 back on after Off.
        return profile.forceCooling ? overlay & ~(1u << 10) : overlay;
    }
};

// Count consecutive ID 7 rejections even after an earlier successful
// write. A disabled entry with no rejections was suppressed by the user.
struct CoolingWrites {
    static bool record(Type result, int32_t &count) {
        if (result == Type::UNKNOWN_DATA_ID)
            count = count >= 0 ? -1 : count - 1;
        else if (result == Type::WRITE_ACK)
            count = 1;
        else if (result == Type::DATA_INVALID)
            count = 0; // the ID itself is known
        return count > -3;
    }
    static bool retryable(bool enabled, int32_t count) {
        return !enabled && count <= -3;
    }
};

// Keep status and due controls ahead of optional reads. Even when a status
// times out after the next deadline, give other requests a turn.
class MasterSchedule {
    uint32_t lastStatus = 0;
    bool yieldStatus = false;
    unsigned cursor = 0;
public:
    template<class StatusFn, class ControlFn, class PollFn>
    bool run(uint32_t now, unsigned count, StatusFn status, ControlFn control, PollFn poll) {
        if (!yieldStatus && now - lastStatus >= 800 && status()) {
            lastStatus = now;
            yieldStatus = true;
            return true;
        }
        yieldStatus = false;
        if (control())
            return true;
        const unsigned slot = cursor;
        cursor = (cursor + 1) % count;
        return poll(slot);
    }
};

// One-shot probes can be silent on appliances without that feature.
// Limit retries per probe, then allow recovery without a reboot.
class ReadSchedule {
    uint32_t lastSent = 0;
    uint8_t attempts = 0;
public:
    bool due(uint32_t now, int interval, bool available) const {
        if (interval < 0 || (interval == 0 && available))
            return false;
        if (!attempts)
            return true;
        const uint32_t delayMs = interval ? interval * 1000u : (attempts < 3 ? 1000u : 60000u);
        return now - lastSent >= delayMs;
    }

    void sent(uint32_t now) {
        lastSent = now;
        if (attempts < 3)
            ++attempts;
    }
};

// At most one conversation may be outstanding on the boiler bus.
class Exchange {
    uint32_t request = 0;
    bool pending = false;
    bool fromRoom = false;
public:
    void start(uint32_t frame, bool relay) {
        request = frame;
        pending = true;
        fromRoom = relay;
    }

    bool accept(uint32_t reply, OpenThermResponseStatus status) {
        const bool valid = pending && status == OpenThermResponseStatus::SUCCESS
                           && Frame::matches(request, reply);
        pending = false;
        return valid;
    }

    bool relay() const { return fromRoom; }
    Type type() const { return Frame::getMessageType(request); }
};

inline Type roomWriteResult(ID id, Type type, uint16_t data) {
    using enum OpenThermMessageID;
    const double value = Frame::getFloat(data);
    bool valid;
    switch (id) {
        case TSet:
        case TsetCH2:
        case CoolingControl:
        case MaxRelModLevelSetting:
            valid = value >= 0 && value <= 100;
            break;
        case Tr:
        case TrCH2:
        case TrSet:
        case TrSetCH2:
            valid = value >= -40 && value <= 127;
            break;
        case MaxTSet:
        case TdhwSet:
        case OpenThermVersionMaster:
            valid = value >= 0 && value <= 127;
            break;
        case MConfigMMemberIDcode:
        case MasterVersion:
            valid = true;
            break;
        default:
            return Type::UNKNOWN_DATA_ID;
    }
    return valid && type == Type::WRITE_DATA ? Type::WRITE_ACK : Type::DATA_INVALID;
}

inline Type readResult(bool supported, bool available) {
    if (!supported)
        return Type::UNKNOWN_DATA_ID;
    return available ? Type::READ_ACK : Type::DATA_INVALID;
}
}
