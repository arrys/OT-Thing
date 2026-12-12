#include "otprotocol.h"
#include "mqttavailability.h"
#include <OpenThermDelay.h>
#include <cassert>
#include <cstdio>

using Frame = OpenThermFrame;
using enum OpenThermMessageID;
using enum OpenThermMessageType;

static void frames() {
    const auto read = Frame::buildRequest(READ_DATA, Tboiler);
    const auto write = Frame::buildRequest(WRITE_DATA, TSet, 0x2000);
    const auto invalid = Frame::buildRequest(INVALID_DATA, TSet);
    assert(read == 0x80190000u);
    assert(invalid == 0x20010000u);
    assert(Frame::matches(read, 0xe0190000u));  // DATA_INVALID
    assert(Frame::matches(read, 0x70190000u));  // UNKNOWN_DATA_ID
    assert(Frame::matches(invalid, Frame::buildResponse(DATA_INVALID, TSet, 0)));
    assert(!Frame::matches(invalid, Frame::buildResponse(WRITE_ACK, TSet, 0)));
    assert(!Frame::isValidRequest(Frame::buildRequest(RESERVED, TSet)));
    const auto ack = Frame::buildResponse(READ_ACK, Tboiler, 0x2280);
    assert(Frame::matches(read, ack));
    assert(!Frame::matches(write, ack));
    assert(!Frame::matches(read, Frame::buildResponse(READ_ACK, Tret, 0)));
    assert(!Frame::matches(read, Frame::buildResponse(WRITE_ACK, Tboiler, 0)));
    assert(Frame::matches(write, Frame::buildResponse(WRITE_ACK, TSet, 0x2000)));
    for (unsigned bit = 0; bit < 32; ++bit)
        assert(!Frame::matches(read, ack ^ (1u << bit)));
}

static void roomOff() {
    enum Mode { MODE_OFF, MODE_HEAT, MODE_AUTO };
    for (Mode flow : {MODE_OFF, MODE_HEAT, MODE_AUTO}) {
        for (Mode room : {MODE_OFF, MODE_HEAT, MODE_AUTO}) {
            const bool enabled = OTProtocol::heatingEnabled(flow, room);
            const auto frame = Frame::buildSetBoilerStatusRequest(enabled, true, true, false, enabled, true);
            const bool heating = flow != MODE_OFF && room != MODE_OFF;
            assert((frame & 0x1100) == (heating ? 0x1100 : 0));
            assert((frame & 0x2600) == 0x2600); // DHW, BLW cooling and summer mode unchanged
        }
    }
}

static void statusParity() {
    for (unsigned flags = 0; flags < 128; ++flags) {
        for (unsigned bit = 0; bit <= 16; ++bit) {
            const uint16_t overlay = bit == 16 ? 0 : 1u << bit;
            const auto frame = Frame::buildSetBoilerStatusRequest(flags & 1, flags & 2,
                flags & 4, flags & 8, flags & 16, flags & 32, flags & 64, overlay);
            assert(std::popcount(frame) % 2 == 0);
            assert(Frame::getDataID(frame) == Status);
            assert(Frame::getMessageType(frame) == READ_DATA);
            assert((frame & 0xffff) == ((flags << 8) | overlay));
        }
    }
}

static void fixedPoint() {
    assert(Frame::fixed88(21.5) == 0x1580);
    assert(Frame::fixed88(-5.25) == 0xfac0);
    assert(Frame::fixed88(4.2) == 0x0433);
    assert(Frame::fixed88(128) == 0x7fff);
    assert(Frame::fixed88(-129) == 0x8000);
    for (unsigned word = 0; word <= 0xffff; ++word)
        assert(Frame::fixed88(Frame::getFloat(word)) == word);
}

static void conversations() {
    using enum OpenThermResponseStatus;
    OTProtocol::Exchange exchange;
    const auto request = Frame::buildRequest(READ_DATA, Tboiler);
    const auto reply = Frame::buildResponse(READ_ACK, Tboiler, 0x2280);
    assert(!exchange.accept(reply, SUCCESS));
    exchange.start(request, true);
    assert(!exchange.accept(reply, INVALID)); // hardware framing error, even with valid bits
    assert(!exchange.accept(reply, SUCCESS));
    exchange.start(request, true);
    assert(!exchange.accept(reply ^ 1, SUCCESS));
    exchange.start(request, true);
    assert(!exchange.accept(Frame::buildResponse(READ_ACK, Toutside, 0), SUCCESS));
    exchange.start(request, true);
    assert(exchange.accept(Frame::buildResponse(DATA_INVALID, Tboiler, 0), SUCCESS));
    assert(exchange.relay());
    exchange.start(request, false);
    assert(exchange.accept(reply, SUCCESS) && !exchange.relay());
    exchange.start(request, true);
    assert(!exchange.accept(reply, TIMEOUT));
    assert(!exchange.accept(reply, SUCCESS));
}

static void roomUnit() {
    using OTProtocol::roomWriteResult;
    assert(roomWriteResult(TSet, WRITE_DATA, 0x6400) == WRITE_ACK);
    assert(roomWriteResult(TSet, WRITE_DATA, 0x6401) == DATA_INVALID);
    assert(roomWriteResult(TsetCH2, WRITE_DATA, 0xffff) == DATA_INVALID);
    assert(roomWriteResult(MaxRelModLevelSetting, WRITE_DATA, 0x3200) == WRITE_ACK);
    assert(roomWriteResult(Tr, WRITE_DATA, 0xfac0) == WRITE_ACK);
    assert(roomWriteResult(TSet, INVALID_DATA, 0) == DATA_INVALID);
    assert(roomWriteResult(Status, WRITE_DATA, 0) == UNKNOWN_DATA_ID);
    assert(roomWriteResult(Tboiler, WRITE_DATA, 0) == UNKNOWN_DATA_ID);
    assert(roomWriteResult(static_cast<OpenThermMessageID>(254), INVALID_DATA, 0) == UNKNOWN_DATA_ID);
    assert(OTProtocol::readResult(false, false) == UNKNOWN_DATA_ID);
    assert(OTProtocol::readResult(true, false) == DATA_INVALID);
    assert(OTProtocol::readResult(true, true) == READ_ACK);
}

static void silentOptionalProbe() {
    // Every transaction takes longer than the 800 ms status period.
    // ID 74 never replies. Other values and heating must still get turns.
    OTProtocol::MasterSchedule schedule;
    OTProtocol::ReadSchedule vent;
    unsigned status = 0, heating = 0, probes = 0, other = 0;
    for (unsigned slot = 0; slot < 60; ++slot) {
        const uint32_t now = 1000 + slot * 1000;
        schedule.run(now, 2, [&] {
            ++status;
            return true;
        }, [&] {
            if (slot % 10 != 1)
                return false;
            ++heating;
            return true;
        }, [&](unsigned index) {
            if (index == 1) {
                ++other;
                return true;
            }
            if (!vent.due(now, 0, false))
                return false;
            ++probes;
            vent.sent(now);
            return true;
        });
    }
    assert(status == 30 && heating == 6 && other == 12 && probes == 3);
    assert(vent.due(120000, 0, false)); // recover after cooldown
    assert(!vent.due(120000, 0, true));
    assert(!vent.due(120000, -1, false));
    vent = {}; // explicit capability refresh
    assert(vent.due(0, 0, false));
    vent.sent(0xfffffff0);
    assert(!vent.due(0, 30, true));
    assert(vent.due(30000, 30, true));
}

static void rejectedStatusSend() {
    OTProtocol::MasterSchedule schedule;
    unsigned tries = 0;
    auto status = [&] { return ++tries == 2; };
    auto idle = [] { return false; };
    auto noPoll = [](unsigned) { return false; };
    assert(!schedule.run(800, 1, status, idle, noPoll));
    assert(schedule.run(801, 1, status, idle, noPoll));
    assert(!schedule.run(802, 1, status, idle, noPoll));
    assert(!schedule.run(1600, 1, status, idle, noPoll));
    assert(tries == 2);
}

static void coolingWriteRecovery() {
    using OTProtocol::CoolingWrites;
    int32_t count = 0;
    assert(!CoolingWrites::retryable(false, count)); // explicit suppression
    for (int pass = 0; pass < 2; ++pass) {
        assert(CoolingWrites::record(UNKNOWN_DATA_ID, count));
        assert(CoolingWrites::record(UNKNOWN_DATA_ID, count));
        assert(CoolingWrites::record(DATA_INVALID, count));
        assert(CoolingWrites::record(UNKNOWN_DATA_ID, count));
        assert(CoolingWrites::record(WRITE_ACK, count));
        assert(CoolingWrites::record(UNKNOWN_DATA_ID, count));
        assert(CoolingWrites::record(UNKNOWN_DATA_ID, count));
        const bool enabled = CoolingWrites::record(UNKNOWN_DATA_ID, count);
        assert(!enabled && CoolingWrites::retryable(enabled, count));
        count = 0; // explicit refresh
    }
    assert(CoolingWrites::record(WRITE_ACK, count));
    assert(!CoolingWrites::retryable(true, count));
}

static void bypassAvailability() {
    OTProtocol::Link appliance, room;
    OTProtocol::Bypass bypass;
    auto status = [&](uint32_t now) {
        return MqttAvailability::status(appliance.connected(now, bypass.enabled()),
                                        room.connected(now, bypass.enabled()));
    };
    bypass.configure(false);
    assert(status(0) == 1);
    appliance.received(5000);
    room.received(5000);
    assert(status(5001) == 7);
    bypass.command(true);
    assert(status(5001) == 1);
    appliance.reset();
    room.reset();
    bypass.command(false);
    assert(status(5002) == 1);
    appliance.received(5003);
    assert(status(10002) == 3 && status(10003) == 1);
    appliance.received(0xfffffffeu);
    assert(status(0) == 3);
}

static void bypassDuringSave() {
    using namespace OTProtocol;
    Bypass bypass;
    assert(bypass.enabled());
    assert(bypass.configure(false)); // normal active Master startup
    const PortConfig queued{OTMODE_MASTER_SLAVE, false};
    assert(bypass.command(true)); // live On after the upload, before apply
    assert(!bypass.configure(queued.bypass));
    const PortConfig applied{queued.mode, bypass.enabled()};
    assert(applied.bypass && !applied.roomPower());
    assert(!bypass.configure(false)); // repeated save cannot drop live On
    assert(bypass.command(false) && !bypass.enabled());
    assert(bypass.configure(true)); // a bypass backup must still win
    assert(!bypass.command(true)); // On while already in bypass also counts
    assert(!bypass.configure(false) && bypass.enabled());
    assert(bypass.command(false));
    assert(bypass.configure(portConfig(4, false, false, true).bypass));
    assert(bypass.enabled());
    Bypass reboot;
    assert(reboot.configure(false) && !reboot.enabled());
}

static void installedController() {
    using namespace OTProtocol;
    // Boot and bypass never enable the room supply, even with a saved room port.
    constexpr PortConfig startup{};
    static_assert(startup.bypass && !startup.roomPower());
    static_assert(!portConfig(0, false, false, true).roomPower());
    static_assert(!portConfig(1, false, false, false).roomPower());
    static_assert(portConfig(1, false, false, true).roomPower());
    static_assert(portConfig(2, true, false, false).roomPower());
    static_assert(!portConfig(2, true, true, true).roomPower());
    static_assert(portConfig(3, true, false, false).roomPower());
    static_assert(!portConfig(3, true, true, true).roomPower());
    static_assert(!portConfig(4, false, false, true).roomPower());

    // 2.59 master with and without a room unit. A modern bypass field takes precedence.
    assert(portConfig(1, false, false, false).mode == OTMODE_MASTER);
    assert(portConfig(1, false, false, true).mode == OTMODE_MASTER_SLAVE);
    assert(portConfig(1, true, false, true).mode == OTMODE_MASTER);
    assert(portConfig(2, false, false, true).mode == OTMODE_REPEATER);
    assert(portConfig(3, true, true, false).bypass);
    assert(portConfig(0, false, false, false).bypass);
    assert(portConfig(4, false, false, false).bypass);

    // BLW Mono + AWHP 11 TR, member 11, DHW present, cooling bit clear.
    const uint16_t config = 0x090b;
    const bool reported = config & (1u << 10);
    const ApplianceProfile blw("blw-mono-awhp-11-tr");
    assert(!ApplianceProfile().hasCooling(reported));
    assert(!ApplianceProfile("unknown").hasCooling(reported));
    assert(ApplianceProfile().hasCooling(true));
    assert(blw.hasCooling(reported) && !reported);
    struct Store {
        bool off = false;
        bool writable = true;
        bool backup = false;
        bool backupWritable = true;
        bool backupCoolingOff() const { return backup; }
        bool setBackupCoolingOff(bool value) {
            if (!backupWritable)
                return false;
            backup = value;
            return true;
        }
        bool blwCoolingOff() const { return off; }
        bool setBlwCoolingOff(bool value) {
            if (value != off && !writable)
                return false;
            off = value;
            return true;
        }
    } store;
    CoolingMode mode;
    const auto status = [&] {
        return Frame::buildSetBoilerStatusRequest(true, true,
            mode.enabled && mode.profile.hasCooling(reported), false, false, false, false,
            mode.statusOverlay(0x0401)) & 0xffff;
    };
    mode.configure(ApplianceProfile(), false, store);
    assert(!mode.enabled && mode.statusOverlay(0x0401) == 0x0401);
    mode.configure(blw, false, store); // old coolOn=false belongs to Default
    assert(mode.enabled && status() == 0x0701);
    assert(mode.demand(78) == 78);
    assert(mode.set(false, store) && store.off && status() == 0x0301);
    assert(mode.demand(78) == 0);
    mode.configure(blw, true, store); // unrelated save
    assert(!mode.enabled && status() == 0x0301);

    CoolingMode rebooted;
    rebooted.configure(blw, true, store);
    assert(!rebooted.enabled);
    assert(rebooted.set(true, store) && !store.off && rebooted.enabled);
    assert(rebooted.set(false, store) && store.off);
    rebooted.configure(ApplianceProfile("unknown"), false, store);
    assert(!rebooted.enabled && !store.off);
    rebooted.configure(blw, false, store);
    assert(rebooted.enabled); // selecting BLW again starts a new request
    store.writable = false;
    assert(rebooted.set(false, store) && !rebooted.enabled && store.backup);
    CoolingMode restored;
    restored.configure(blw, true, store);
    assert(!restored.enabled && restored.demand(78) == 0);
    store.backupWritable = false;
    assert(!restored.set(true, store) && !restored.enabled);
    store.backupWritable = true;
    assert(restored.set(true, store) && !store.backup && restored.enabled);
    assert(restored.set(false, store) && store.backup);
    restored.configure(ApplianceProfile(), false, store);
    restored.configure(blw, false, store);
    assert(restored.enabled && !store.backup);
    store.backupWritable = false;
    assert(!rebooted.set(false, store) && !rebooted.enabled);
    rebooted.configure(blw, true, store);
    assert(!rebooted.enabled); // a failed write must still stop the current request
    rebooted.configure(ApplianceProfile(), true, store);
    assert(rebooted.enabled && !rebooted.profile.hasCooling(reported));
    assert(Frame::matches(Frame::buildRequest(READ_DATA, SConfigSMemberIDcode),
                          Frame::buildResponse(READ_ACK, SConfigSMemberIDcode, config)));
}

static void portTiming() {
    OpenThermDelay idle;
    assert(idle.ready(0));
    assert(idle.ready(0x80000000u));
    assert(idle.ready(0xffffffffu));

    OpenThermDelay port;
    port.extend(1000, 100);
    assert(!port.ready(100999));
    assert(port.ready(101000));
    assert(port.ready(101000u + 0x80000000u));
    assert(port.ready(1000)); // a whole micros() period later

    const uint32_t start = 0xfffff000u;
    port.extend(start, 50);
    port.extend(start + 5000, 10); // do not shorten the response delay
    assert(!port.ready(start + 49999));
    port.extend(start + 49999, 20);
    assert(!port.ready(start + 69998));
    assert(port.ready(start + 69999));
}

int main() {
    silentOptionalProbe();
    rejectedStatusSend();
    portTiming();
    coolingWriteRecovery();
    bypassAvailability();
    bypassDuringSave();
    installedController();
    frames();
    conversations();
    roomUnit();
    roomOff();
    statusParity();
    fixedPoint();
    puts("OpenTherm tests passed");
}
