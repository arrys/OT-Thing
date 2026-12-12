#include <WiFi.h>
#include "otcontrol.h"
#include "auxInput.h"
#include "command.h"
#include "HADiscLocal.h"
#include "mqtt.h"
#include "hwdef.h"
#include "portal.h"
#include "sensors.h"
#include "devstatus.h"

const char SLAVE_BRAND[] PROGMEM = "Seegel Systeme";

using enum OpenThermMessageID;

OTControl otcontrol;

// Keep protocol values within the operating range of each local control.
static double clipOt(const double v, const double lo, const double hi) {
    if (isnan(v))
        return lo;
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static double otFloat(const uint32_t msg, const double lo, const double hi) {
    return clipOt(OpenTherm::getFloat(msg), lo, hi);
}

class SemMaster {
private:
    BaseType_t result;
public:
    SemMaster(const uint16_t timeout) {
        result = xSemaphoreTakeRecursive(otcontrol.master.mutex, (TickType_t) timeout / portTICK_PERIOD_MS);
        wait();
    }

    ~SemMaster() {
        if (result == true) {
            wait();
            xSemaphoreGiveRecursive(otcontrol.master.mutex);
        }
    }

    operator bool() {
        return (result == pdTRUE) && otcontrol.master.hal.isReady();
    }

    void wait() {
        if (result == pdTRUE) {
            TickType_t start = xTaskGetTickCount();

            while (!otcontrol.master.hal.isReady()) {
                if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(2000))
                    break;

                otcontrol.hwYield();
            }
        }
    }
};

void IRAM_ATTR handleIrqMaster() {
    otcontrol.masterPinIrq();
}

void IRAM_ATTR handleIrqSlave() {
    otcontrol.slavePinIrq();
}

//OpenTherm master callback
void otCbMaster(unsigned long response, OpenThermResponseStatus status) {
    otcontrol.OnRxMaster(response, status);
}

//OpenTherm slave callback
void otCbSlave(unsigned long response, OpenThermResponseStatus status) {
    otcontrol.OnRxSlave(response, status);
}

OTControl::OTInterface::OTInterface(const uint8_t inPin, const uint8_t outPin, const bool isSlave):
        hal(inPin, outPin, isSlave) {
    resetCounters();
    mutex = xSemaphoreCreateRecursiveMutex();
}

bool OTControl::OTInterface::sendRequest(const char source, const unsigned long msg) {
    const bool sent = hal.sendRequestAsync(msg);

    if (sent) {
        if (source)
            command.sendOtEvent(source, msg);
        txCount++;
        lastTx = millis();
    }

    return sent;
}

void OTControl::OTInterface::resetCounters() {
    txCount = 0;
    rxCount = 0;
    timeoutCount = 0;
    invalidCount = 0;
}

void OTControl::OTInterface::onReceive(const char source, const unsigned long msg) {
    if (source)
        command.sendOtEvent(source, msg);
    rxCount++;
    lastRx = millis();
}

bool OTControl::OTInterface::sendResponse(const char source, const unsigned long msg) {
    uint32_t temp = millis();

    while (true) {
        if (hal.sendResponse(msg)) {
            if (source)
                command.sendOtEvent(source, msg);

            txCount++;
            lastTx = millis();
            return true;
        }
        if (millis() - temp > 300)
            return false;

        hal.process();
        yield();
    }
}

bool OTControl::OTInterface::isConnected() const {
    return rxCount != 0 && millis() - lastRx < 5000;
}

void OTControl::OTInterface::writeJson(JsonObject &obj) const {
    obj["connected"] = isConnected();
    obj[FPSTR(STR_STATKEY_TXCOUNT)] = txCount;
    obj[FPSTR(STR_STATKEY_RXCOUNT)] = rxCount;
}

OTControl::OTControl():
        lastBoilerStatus(0),
        otMode(OTMODE_MASTER_SLAVE),
        slaveApp(SLAVEAPP_HEATCOOL),
        chcontrol{CHcontrol(0), CHcontrol(1)},
        setBoilerRequest{OTWRSetBoilerTemp(0), OTWRSetBoilerTemp(1)},
        setRoomTemp{OTWRSetRoomTemp(0), OTWRSetRoomTemp(1)},
        setRoomSetPoint{OTWRSetRoomSetPoint(0), OTWRSetRoomSetPoint(1)},
        master(GPIO_OTMASTER_IN, GPIO_OTMASTER_OUT, false),
        slave(GPIO_OTSLAVE_IN, GPIO_OTSLAVE_OUT, true) {
}

void OTControl::begin() {
    pinMode(GPIO_OTRED_LED, OUTPUT);
    pinMode(GPIO_OTGREEN_LED, OUTPUT);
    pinMode(GPIO_STEPUP_ENABLE, OUTPUT); // +24V enable for room unit (OT slave)
    pinMode(GPIO_BYPASS_RELAY, OUTPUT); // relay

    setLedOTGreen(false);
    setLedOTRed(false);

    master.hal.begin(handleIrqMaster, otCbMaster);
    slave.hal.begin(handleIrqSlave, otCbSlave);

    setOTMode(OTMODE_MASTER_SLAVE);
}

void OTControl::masterPinIrq() {
    bool state = digitalRead(GPIO_OTMASTER_IN);

    if (otMode == OTMODE_MASTER) // in master mode green LED is used for RX, red LED for TX
        setLedOTGreen(state);
    else
        setLedOTRed(state);

    master.hal.handleInterrupt();
}

void OTControl::slavePinIrq() {
    const bool state = digitalRead(GPIO_OTSLAVE_IN);
    setLedOTGreen(state);
    slave.hal.handleInterrupt();
}

void OTControl::setOTMode(const OTMode mode) {
    otMode = mode;

    // set bypass relay
    digitalWrite(GPIO_BYPASS_RELAY, !bypass);

    // set +24V stepup up
    bool slaveEn = (mode == OTMODE_MASTER_SLAVE) || (mode == OTMODE_REPEATER);
    digitalWrite(GPIO_STEPUP_ENABLE, slaveEn && !bypass);

    for (auto *valobj: slaveValues) {
        const bool sup = std::find(suppressedMessages.begin(), suppressedMessages.end(), valobj->getId()) != suppressedMessages.end();
        valobj->init(!sup && isMaster());
    }

    for (auto *valobj: masterValues) {
        const bool sup = std::find(suppressedMessages.begin(), suppressedMessages.end(), valobj->getId()) != suppressedMessages.end();
        valobj->init(!sup);
    }

    for (auto *valobj: roomUnitValues)
        valobj->init(true);

    master.hal.setAlwaysReceive(mode == OTMODE_REPEATER);

    SemMaster sem(100);
    delay(200); // give some time for master to switch to new mode
    master.hal.requestLowPower();
}

bool OTControl::getOverrideEnabled() const {
    return (otMode == OTMODE_MASTER_SLAVE) || (otMode == OTMODE_REPEATER);
}

void OTControl::setBypass(const bool bypass) {
    if (this->bypass != bypass) {
        this->bypass = bypass;
        setOTMode(otMode);
    }
}

void OTControl::setSummerMode(const bool summerMode) {
    boilerCtrl.summerMode = summerMode;
}

void OTControl::setDhwBlocking(const bool dhwBlocking) {
    boilerCtrl.dhwBlocking = dhwBlocking;
}

bool OTControl::getFlame() const {
    return OTValue::status->getFlame();
}

// return weather a slave (e. g. boiler) is connected to OTthing's master interface
bool OTControl::masterConnected() const {
    return master.isConnected();
}

// return weather a master (e. g. roomunit) is connected to OTthing's slave interface
bool OTControl::slaveConnected() const {
    return slave.isConnected();
}

void OTControl::hwYield() {
    vTaskDelay(1);
    master.hal.process();
    slave.hal.process();

    if (otMode == OTMODE_MASTER) {
        // in OTMASTER mode use OT LEDs as master TX & RX
        if (millis() > master.lastTx + 50)
            setLedOTRed(false);
    }
}

void OTControl::loop() {
    if (bypass)
        return;

    hwYield();

    const bool newFlame = getFlame();
    if (newFlame != FlameStats::currentFlame)
        flameStats.flameChange(newFlame);

    for (int ch=0; ch<NUM_HEATCIRCUITS; ch++) {
        if (!OTValue::slaveConfig->hasCh(ch))
            continue;
        bool force = chcontrol[ch].loop();

        if (millis() > nextPiCtrl) {
            chcontrol[ch].loopRoomComp();
            chcontrol[ch].loopReturnLimit();
            force = true;
        }

        if (force)
            setBoilerRequest[ch].force();

        if (newFlame != FlameStats::currentFlame)
            chcontrol[ch].flameChange(newFlame);
    }
    FlameStats::currentFlame = newFlame;

    if (millis() > nextPiCtrl)
        nextPiCtrl = millis() + PI_INTERVAL * 1000;

    if (OTValue::slaveConfig->hasDHW())
        dhwControl.loop();

    if (!discFlag)
        discFlag = sendDiscovery();

    flameStats.loop();

    SemMaster sem(10);
    if (!sem)
        return;

    if (isMaster()) {
        if (setProdVersion) {
            setProdVersion.send(0x0100);
            return;
        }

        if (setOTVersion) {
            setOTVersion.send(OpenTherm::fixed88(4.2));
            return;
        }

        if (setMasterConfigMember) {
            setMasterConfigMember.send((0<<8) | masterMemberId);
            return;
        }

        for (int ch=0; ch<NUM_HEATCIRCUITS; ch++) {
            if (!OTValue::slaveConfig->hasCh(ch))
                continue;

            double temp;
            if (setRoomTemp[ch] && roomTemp[ch].get(temp)) {
                setRoomTemp[ch].sendFloat(temp);
                return;
            }
            if (setRoomSetPoint[ch] && roomSetPoint[ch].get(temp)) {
                setRoomSetPoint[ch].sendFloat(temp);
                return;
            }
        }

        static int iSlaveVal = 0;
        if (slaveValues[iSlaveVal]->process())
            return;

        if (slaveApp == SLAVEAPP_HEATCOOL) {
            for (int ch=0; ch<NUM_HEATCIRCUITS; ch++) {
                if (!OTValue::slaveConfig->hasCh(ch))
                    continue;
                if (setBoilerRequest[ch]) {
                    double flow = chcontrol[ch].getFlow();
                    if (!chcontrol[ch].getChOn() && !chcontrol[ch].masterOverrideTempActive() && boilerConfig.useChOffTemp)
                        flow = boilerConfig.chOffTemp;

                    setBoilerRequest[ch].sendFloat(flow);
                    return;
                }
            }

            if (OTValue::slaveConfig->hasDHW() && dhwControl.setDhwRequest && !noDhwSet) {
                double tmp = dhwControl.getTemp();
                dhwControl.setDhwRequest.sendFloat(tmp);
                return;
            }

            if (OTValue::slaveConfig->hasCooling() && setCoolingCtrlSetpoint) {
                setCoolingCtrlSetpoint.sendFloat(boilerCtrl.coolingCtrl);
                return;
            }

            if (!outsideTemp.isOtSource() && setOutsideTemp) {
                double t;
                if (outsideTemp.get(t)) {
                    setOutsideTemp.sendFloat(t);
                    return;
                }
            }

            if (setMaxModulation) {
                setMaxModulation.sendFloat(boilerCtrl.maxModulation);
                return;
            }

            if (setMaxCh) {
                double maxCh = chcontrol[0].getFlowMax();
                if (OTValue::slaveConfig->hasCh(1) && (chcontrol[1].getFlowMax() > maxCh))
                    maxCh = chcontrol[1].getFlowMax();
                setMaxCh.sendFloat(maxCh);
                return;
            }

            if (millis() > lastBoilerStatus + 800) {
                unsigned long req = OpenTherm::buildSetBoilerStatusRequest(
                    chcontrol[0].getChOn(),
                    dhwControl.getOn(),
                    boilerCtrl.coolOn && OTValue::slaveConfig->hasCooling(),
                    boilerConfig.otc,
                    chcontrol[1].getChOn() || boilerConfig.ch2AlwaysOn,
                    boilerCtrl.summerMode,
                    boilerCtrl.dhwBlocking, statusReqOvl);
                // Only consume the poll slot if the frame was actually accepted,
                // otherwise a dropped request costs a full 800ms cycle.
                if (sendRequest('T', req))
                    lastBoilerStatus = millis();
                return;
            }
        }

        if (slaveApp == SLAVEAPP_VENT) {
            if (ventCtrl.loop())
                return;
        }

        iSlaveVal = (iSlaveVal + 1) % ((sizeof(slaveValues) / sizeof(slaveValues[0])));

        if (id_scan < 256) {
            OTValue *val = OTValue::getSlaveValue(static_cast<OpenThermMessageID>(id_scan));
            if (val == nullptr)
                val = OTValue::getMasterValue(static_cast<OpenThermMessageID>(id_scan));
            while ((val != nullptr) && (id_scan < 256)) {
                id_scan++;
                val = OTValue::getSlaveValue(static_cast<OpenThermMessageID>(id_scan));
                if (val == nullptr)
                    val = OTValue::getMasterValue(static_cast<OpenThermMessageID>(id_scan));
            }
            if (id_scan < 256) {
                uint32_t req = OpenTherm::buildRequest(OpenThermMessageType::READ, static_cast<OpenThermMessageID>(id_scan), 0);
                sendRequest('T', req);
                id_scan++;
                return;
            }
        }

        if (extraIterator != extraValues.end()) {
            uint32_t req = OpenTherm::buildRequest(OpenThermMessageType::READ, extraIterator->first, 0);
            sendRequest('T', req);
            ++extraIterator;
            return;
        }
        else
            extraIterator = extraValues.begin();
    }
}

bool OTControl::isMaster() const {
    return (otMode == OTMODE_MASTER) || (otMode == OTMODE_MASTER_SLAVE);
}

bool OTControl::hasSlave() const {
    return (otMode == OTMODE_REPEATER) || (otMode == OTMODE_MASTER_SLAVE);
}

bool OTControl::sendRequest(const char source, const unsigned long msg) {
    const bool sent = master.sendRequest(source, msg);
    // Only cache the value and light the TX LED when the frame really went out,
    // otherwise the cached master value and the LED claim data never sent.
    if (sent)
        exchange.start(msg, source == 0 && otMode == OTMODE_REPEATER);
    if (sent && isMaster()) {
        OTValue *val = OTValue::getMasterValue(OpenTherm::getDataID(msg));
        if (val) {
            const auto mt = OpenTherm::getMessageType(msg);
            val->setValue(mt, msg & 0xFFFF);
        }
        setLedOTRed(true); // when we're OTMASTER use red LED as TX LED
    }

    return sent;
}

void OTControl::sendResponse(const unsigned long msg, const char source) {
    if (!slave.sendResponse(source, msg))
        return;
    OTValue *val = OTValue::getroomUnitValue(OpenTherm::getDataID(msg));
    if (val) {
        const auto mt = OpenTherm::getMessageType(msg);
        val->setMsgResult(mt);
    }
}

void OTControl::setOtValue(OTValue *otval, const OpenThermMessageType mt, const uint16_t data) {
    if (otval) {
        otval->setValue(mt, data);
        const OpenThermMessageID id = otval->getId();
        // RAM 786 room units send the setpoint in a read request.
        if (otval->isDataMessage(mt) || (id == TrSet && mt == OpenThermMessageType::READ_DATA)) {
            const double d = OpenTherm::getFloat(data);
            switch (id) {
            case Toutside:
                outsideTemp.set(clipOt(d, -50, 60), Sensor::SOURCE_OT);
                break;
            case Tret:
                returnTemp[0].set(clipOt(d, 0, 100), Sensor::SOURCE_OT);
                break;
            case Tr:
            case TrCH2:
                roomTemp[id == TrCH2].set(clipOt(d, 0, 50), Sensor::SOURCE_OT);
                break;
            case TrSet:
            case TrSetCH2:
                roomSetPoint[id == TrSetCH2].set(clipOt(d, 5, 35), Sensor::SOURCE_OT);
                break;
            default:
                break;
            }
        }
    }
}

void OTControl::resetScheduler(const uint8_t channel) {
    if (channel < NUM_HEATCIRCUITS)
        chcontrol[channel].resetScheduler();
}

void OTControl::startScanIds() {
    id_scan = 0;
}

void OTControl::OnRxMaster(const unsigned long msg, const OpenThermResponseStatus status) {
    using enum OpenThermMessageType;
    if (!exchange.accept(msg, status)) {
        if (status == OpenThermResponseStatus::TIMEOUT) {
            master.timeoutCount++;
            portal.textAll(F("RX master timeout"));
        } else {
            master.invalidCount++;
            command.sendOtEvent('E', msg);
        }
        return;
    }

    const auto id = OpenTherm::getDataID(msg);
    const auto mt = OpenTherm::getMessageType(msg);
    const auto requestType = exchange.type();
    uint32_t reply = msg;
    if (exchange.relay() && otMode == OTMODE_REPEATER && !bypass) {
        // Preserve negative replies. Never turn a failed conversation into an ACK.
        double t;
        if (id == Toutside && mt == READ_ACK && !outsideTemp.isOtSource() && outsideTemp.get(t))
            reply = OpenTherm::buildResponse(mt, id, OpenTherm::fixed88(t));
        if (id == TdhwSet && (mt == READ_ACK || mt == WRITE_ACK))
            reply = OpenTherm::buildResponse(mt, id, OpenTherm::fixed88(dhwControl.getSetpointRU()));
        sendResponse(reply);
    }

    master.onReceive(reply == msg ? 'B' : 'A', reply);
    if (requestType == READ_DATA) {
        if (auto *val = OTValue::getSlaveValue(id))
            setOtValue(val, mt, reply & 0xffff);
        else if (mt == READ_ACK)
            extraValues[id] = msg & 0xffff;
    }
    if (requestType != READ_DATA || id == Status || id == StatusVentilationHeatRecovery) {
        if (auto *val = OTValue::getMasterValue(id))
            val->setMsgResult(mt);
    }
}

unsigned long OTControl::buildBrandResponse(const OpenThermMessageID id, const String &str, const uint8_t idx) {
    uint16_t msg = (str.length() + 1) << 8;
    if ((idx) < str.length())
        msg |= str[idx];

    return OpenTherm::buildResponse(OpenThermMessageType::READ_ACK, id, msg);
}

void OTControl::OnRxSlave(const unsigned long msg, const OpenThermResponseStatus status) {
    if (status != OpenThermResponseStatus::SUCCESS || !OpenTherm::isValidRequest(msg)) {
        slave.invalidCount++;
        return;
    }

    if (otMode == OTMODE_REPEATER) {
        relayRequest(msg);
        return;
    }

    slave.onReceive('S', msg);
    if (OpenTherm::getMessageType(msg) == OpenThermMessageType::READ_DATA)
        replyToRead(msg);
    else
        replyToWrite(msg);
}

void OTControl::replyToRead(uint32_t msg) {
    const auto id = OpenTherm::getDataID(msg);
    auto *otval = OTValue::getSlaveValue(id);
    auto resp = OpenTherm::buildResponse(OpenThermMessageType::DATA_INVALID, id, 0);
    switch (id) {
    case Toutside: {
        double t;
        if (outsideTemp.get(t))
            resp = OpenTherm::buildResponse(OpenThermMessageType::READ_ACK, id, OpenTherm::fixed88(t));
        break;
    }

    case TdhwSet: {
        double tmp = dhwControl.getSetpointRU();
        resp = OpenTherm::buildResponse(OpenThermMessageType::READ_ACK, id, OpenTherm::fixed88(tmp));
        break;
    }

    case DayTime:
    case Date:
    case Year: {
        struct tm now;
        if (getLocalTime(&now, 0)) {
            const unsigned day = now.tm_wday == 0 ? 7 : now.tm_wday;
            uint16_t data = now.tm_year + 1900;
            if (id == DayTime)
                data = (day << 13) | (now.tm_hour << 8) | now.tm_min;
            else if (id == Date)
                data = ((now.tm_mon + 1) << 8) | now.tm_mday;
            resp = OpenTherm::buildResponse(OpenThermMessageType::READ_ACK, id, data);
        }
        break;
    }

    case Brand: {
        String brand = PSTR(SLAVE_BRAND);
        resp = buildBrandResponse(id, brand, msg >> 8);
        break;
    }

    case BrandVersion: {
        String brandVersion = PSTR(BUILD_VERSION);
        resp = buildBrandResponse(id, brandVersion, msg >> 8);
        break;
    }

    case BrandSerialNumber: {
        String mac = WiFi.macAddress();
        resp = buildBrandResponse(id, mac, msg >> 8);
        break;
    }

    case Status: {
        // respond with masterstatus from roomunit and slavestatus from boiler
        uint16_t data = (msg & 0xFF00) | (otval->getValue() & 0x00FF);
        resp = OpenTherm::buildResponse(OpenThermMessageType::READ_ACK, id, data);
        chcontrol[0].ovrdOn.value = (msg & (1<<OTValueMasterStatus::BIT_CH_ENABLE)) != 0;
        chcontrol[1].ovrdOn.value = (msg & (1<<OTValueMasterStatus::BIT_CH2_ENABLE)) != 0;
        dhwControl.setOnRU((msg & (1<<OTValueMasterStatus::BIT_DHW_ENABLE)) != 0);
        break;
    }

    case Tret: {
        double t;
        if (returnTemp[0].get(t))
            resp = OpenTherm::buildResponse(OpenThermMessageType::READ_ACK, id, OpenTherm::fixed88(t));
        break;
    }

    default: {
        const bool available = otval && otval->isEnabled() && otval->isSet();
        const auto result = OTProtocol::readResult(otval && otval->isEnabled(), available);
        resp = OpenTherm::buildResponse(result, id, available ? otval->getValue() : 0);
        break;
    }
    }
    sendResponse(resp, 'P');
    setOtValue(OTValue::getroomUnitValue(id), OpenThermMessageType::READ_DATA, msg & 0xffff);
}

void OTControl::replyToWrite(uint32_t msg) {
    const auto id = OpenTherm::getDataID(msg);
    const auto mt = OpenTherm::getMessageType(msg);
    const uint16_t data = msg & 0xffff;
    const auto result = OTProtocol::roomWriteResult(id, mt, data);
    const bool accepted = result == OpenThermMessageType::WRITE_ACK;
    sendResponse(OpenTherm::buildResponse(result, id, accepted ? data : 0), 'P');
    if (!accepted)
        return;

    if (id == TSet || id == TsetCH2) {
        const unsigned ch = id == TsetCH2;
        chcontrol[ch].ovrdTemp.value = OpenTherm::getFloat(data);
        if (chcontrol[ch].ovrdTemp.active)
            setBoilerRequest[ch].force();
    } else if (id == TdhwSet) {
        dhwControl.setSetpointRU(otFloat(msg, 5, 80));
    }
    setOtValue(OTValue::getroomUnitValue(id), mt, data);
}

void OTControl::relayRequest(uint32_t msg) {
    const auto id = OpenTherm::getDataID(msg);
    const auto mt = OpenTherm::getMessageType(msg);
    uint32_t newMsg = msg;
    // forward received request to boiler
    // data to boiler can be modified here
    bool noForward = false;
    if (OTValue::isDataMessage(id, mt)) {
        switch (id) {
        case TSet:
        case TsetCH2: {
            auto &ch = chcontrol[id == TsetCH2];
            if (ch.ovrdTemp.active)
                newMsg = OpenTherm::buildRequest(mt, id, OpenTherm::temperatureToData(ch.getFlow()));
            break;
        }

        case TdhwSet:
            dhwControl.setSetpointRU(otFloat(msg, 5, 80));
            if (noDhwSet) {
                noForward = true;
                sendResponse(OpenTherm::buildResponse(OpenThermMessageType::WRITE_ACK, id, msg & 0xFFFF), 'P');
            }
            else
                newMsg = OpenTherm::buildRequest(mt, id, OpenTherm::temperatureToData(dhwControl.getTemp()));
            break;

        case Status:
            for (int i=0; i<NUM_HEATCIRCUITS; i++) {
                if (chcontrol[i].ovrdOn.active) {
                    const uint8_t bit = (i == 0) ? OTValueMasterStatus::BIT_CH_ENABLE : OTValueMasterStatus::BIT_CH2_ENABLE;
                    if (chcontrol[i].getChOn())
                        newMsg |= 1<<bit; // CHx enable
                    else
                        newMsg &= ~(1<<bit); // CHx disable
                }
            }

            dhwControl.setOnRU((msg & (1<<OTValueMasterStatus::BIT_DHW_ENABLE)) != 0);
            if (dhwControl.getOn())
                newMsg |= 1<<OTValueMasterStatus::BIT_DHW_ENABLE; // DHW enable
            else
                newMsg &= ~(1<<OTValueMasterStatus::BIT_DHW_ENABLE); // DHW disable

            newMsg = OpenTherm::buildRequest(OpenThermMessageType::READ_DATA, id, newMsg & 0xFFFF);
            break;

        default:
            break;
        }
    }

    if (!noForward) {
        slave.onReceive((msg == newMsg) ? 'T' : 'R', newMsg);
        SemMaster sem(500);
        if (sem && sendRequest(0, newMsg))
            setOtValue(OTValue::getMasterValue(id), mt, newMsg & 0xffff);
    }
    if (auto *room = OTValue::getroomUnitValue(id))
        room->setValue(mt, msg & 0xffff);
}

void OTControl::getJson(JsonObject &obj) {
    JsonObject jSlave = obj[FPSTR(STR_STATKEY_SLAVE)].to<JsonObject>();
    for (auto *valobj: slaveValues)
        valobj->getJson(jSlave);

    const bool slaveConnected = !bypass && masterConnected();
    jSlave[F("connected")] = slaveConnected;

    if (OTValue::status->isSet())
        flameStats.writeJson(jSlave);

    JsonObject jMaster = obj[FPSTR(STR_STATKEY_MASTER)].to<JsonObject>();
    master.writeJson(jMaster);
    jMaster[F("invalidCount")] = master.invalidCount;
    if (isMaster())
        jMaster[F("timeouts")] = master.timeoutCount;
    for (auto *valobj: masterValues)
        valobj->getJson(jMaster, true);

    if (hasSlave()) {
        JsonObject jRu = obj[FPSTR(STR_STATKEY_ROOMUNIT)].to<JsonObject>();
        slave.writeJson(jRu);
        jRu[F("invalidCount")] = slave.invalidCount;

        String sp;
        switch (slave.hal.getSmartPowerState()) {
        case OpenThermSmartPower::SMART_POWER_LOW:
            sp = F("low");
            break;
        case OpenThermSmartPower::SMART_POWER_MEDIUM:
            sp = F("medium");
            break;
        case OpenThermSmartPower::SMART_POWER_HIGH:
            sp = F("high");
            break;
        }
        jRu[F("smartPower")] = sp;

        for (auto *valobj: roomUnitValues)
            valobj->getJson(jRu, true);
    }

    JsonArray hcarr = obj[F("heatercircuit")].to<JsonArray>();
    for (int i=0; i<NUM_HEATCIRCUITS; i++) {
        if (!OTValue::slaveConfig->hasCh(i))
            continue;

        JsonObject hc = hcarr.add<JsonObject>();
        chcontrol[i].getJson(hc);
    }

    if (OTValue::slaveConfig->hasDHW()) {
        JsonObject jDhw = obj[FPSTR(STR_STATKEY_DHW)].to<JsonObject>();
        dhwControl.getJson(jDhw);
        obj[FPSTR(STR_STATKEY_DHWBLOCKING)] = boilerCtrl.dhwBlocking;
    }

    JsonObject appliance = obj[F("appliance")].to<JsonObject>();
    appliance[F("profile")] = isCoolingForced() ? "blw-mono-awhp-11-tr" : "default";
    appliance[F("coolingForced")] = isCoolingForced();
    appliance[F("coolingSupported")] = OTValue::slaveConfig->hasCooling();
    // A capability report describes the appliance's current advertised support,
    // independently of the selected profile and actual compressor activity.
    if (slaveConnected && OTValue::slaveConfig->hasFreshReport())
        appliance[F("coolingReported")] = OTValue::slaveConfig->reportsCooling();
    else
        appliance[F("coolingReported")] = nullptr;

    if (OTValue::slaveConfig->hasCooling()) {
        JsonObject jCooling = obj[FPSTR(STR_STATKEY_COOLING)].to<JsonObject>();
        jCooling[FPSTR(STR_STATKEY_CTRLMODE)] = boilerCtrl.coolOn;
        jCooling[FPSTR(STR_STATKEY_SETPOINT)] = boilerCtrl.coolingCtrl;
        if (boilerCtrl.coolOn) {
            if (OTValue::status->getCoolingActive())
                jCooling[FPSTR(STR_STATKEY_ACTION)] = FPSTR(HA_ACTION_COOLING);
            else
                jCooling[FPSTR(STR_STATKEY_ACTION)] = FPSTR(HA_ACTION_IDLE);
        }
        else
            jCooling[FPSTR(STR_STATKEY_ACTION)] = FPSTR(HA_ACTION_OFF);
    }

    if (OTValue::isSet(StatusVentilationHeatRecovery)) {
        JsonObject jVent = obj[FPSTR(STR_STATKEY_VENT)].to<JsonObject>();
        ventCtrl.getJson(jVent);
    }

    obj[FPSTR(STR_STATKEY_BYPASS)] = bypass;
    obj[FPSTR(STR_STATKEY_SUMMERMODE)] = boilerCtrl.summerMode;

    if (!extraValues.empty()) {
        JsonObject jExtra = obj[FPSTR("scanned")].to<JsonObject>();

        for ( const auto &[key, value]: extraValues )
            jExtra[String((static_cast<uint8_t>(key)))] = value;
    }
}

bool OTControl::sendDiscovery() {
    for (auto *valobj: slaveValues)
        valobj->refreshDisc();

    for (auto *valobj: masterValues)
        valobj->refreshDisc();

    for (auto *valobj: roomUnitValues)
        valobj->refreshDisc();

    bool discFlag = true;
    const bool isHeatCool = (slaveApp == SLAVEAPP_HEATCOOL);

    haDisc.createNumber(F("outside temperature"), Mqtt::TOPIC_OUTSIDETEMP);
    haDisc.setDeviceClass(FPSTR(HA_DEVICE_CLASS_TEMPERATURE));
    haDisc.setUnit(FPSTR(HA_UNIT_CELSIUS));
    haDisc.setMinMax(-30, 45, 0.1);
    haDisc.setOTThingAvailability();
    discFlag &= haDisc.publish(outsideTemp.isMqttSource(), Mqtt::VALTMPL_ROOT, PSTR("outsideTemp.current"));

    discFlag &= chcontrol[0].sendDiscoveries(isHeatCool);

    discFlag &= ventCtrl.sendDiscoveries(slaveApp == SLAVEAPP_VENT);

    haDisc.createNumber(F("Max. modulation"), Mqtt::TOPIC_MAXMODULATION);
    haDisc.setMinMax(0, 100, 1);
    haDisc.setUnit(FPSTR(HA_UNIT_PERCENT));
    haDisc.setOTThingAvailability();
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_MASTER, getOTname(OpenThermMessageID::MaxRelModLevelSetting));

    haDisc.createSensor(F("flame ratio"), F("flame_ratio"));
    haDisc.setDeviceClass(F("power_factor"));
    haDisc.setUnit(FPSTR(HA_UNIT_PERCENT));
    haDisc.setSlaveAvailability();
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_DUTY);

    haDisc.createSensor(F("burner starts /h"), F("flame_freq"));
    haDisc.setUnit(F("/h"));
    haDisc.setSlaveAvailability();
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_FREQ);

    haDisc.createSensor(F("flametime per cycle"), F("flame_on"));
    haDisc.setUnit(FPSTR(HA_UNIT_MIN));
    haDisc.setSlaveAvailability();
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_ONTIME);

    haDisc.createSensor(F("pausetime per cycle"), F("flame_off"));
    haDisc.setSlaveAvailability();
    haDisc.setUnit(FPSTR(HA_UNIT_MIN));
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_OFFTIME);

    haDisc.createSensor(F("current on time"), F("current_on_time"));
    haDisc.setDeviceClass(PSTR(HA_DEVICE_CLASS_DURATION));
    haDisc.setSlaveAvailability();
    haDisc.setUnit(FPSTR(HA_UNIT_MIN));
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_CURRENTONTIME);

    haDisc.createSensor(F("last on time"), F("last_on_time"));
    haDisc.setDeviceClass(PSTR(HA_DEVICE_CLASS_DURATION));
    haDisc.setSlaveAvailability();
    haDisc.setUnit(FPSTR(HA_UNIT_MIN));
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_LASTONTIME);

    haDisc.createSensor(F("current off time"), F("current_off_time"));
    haDisc.setDeviceClass(PSTR(HA_DEVICE_CLASS_DURATION));
    haDisc.setSlaveAvailability();
    haDisc.setUnit(FPSTR(HA_UNIT_MIN));
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_CURRENTOFFTIME);

    haDisc.createSensor(F("last off time"), F("last_off_time"));
    haDisc.setDeviceClass(PSTR(HA_DEVICE_CLASS_DURATION));
    haDisc.setSlaveAvailability();
    haDisc.setUnit(FPSTR(HA_UNIT_MIN));
    discFlag &= haDisc.publish(isHeatCool, Mqtt::VALTMPL_FLAMESTATS, STR_STATKEY_FLAMESTATS_LASTOFFTIME);

    haDisc.createSwitch(F("bypass"), Mqtt::TOPIC_BYPASS);
    haDisc.setValueTemplate(mqtt.getValueTemplateBool(Mqtt::VALTMPL_ROOT, STR_STATKEY_BYPASS));
    haDisc.setOTThingAvailability();
    discFlag &= haDisc.publish(true);

    haDisc.createSwitch(F("summer mode"), Mqtt::TOPIC_SUMMERMODE);
    haDisc.setValueTemplate(mqtt.getValueTemplateBool(Mqtt::VALTMPL_ROOT, STR_STATKEY_SUMMERMODE));
    haDisc.setOTThingAvailability();
    discFlag &= haDisc.publish(isHeatCool);

    haDisc.createBinarySensor(F("master connection"), F("master_connection"), HA_DEVICE_CLASS_CONNECTIVITY);
    haDisc.setValueTemplate(mqtt.getValueTemplateBool(Mqtt::VALTMPL_MASTER_ROOT, STR_STATKEY_CONNECTED));
    haDisc.setOTThingAvailability();
    discFlag &= haDisc.publish(true);

    haDisc.createBinarySensor(F("slave connection"), F("slave_connection"), HA_DEVICE_CLASS_CONNECTIVITY);
    haDisc.setValueTemplate(mqtt.getValueTemplateBool(Mqtt::VALTMPL_ROOMUNIT_ROOT, STR_STATKEY_CONNECTED));
    haDisc.setOTThingAvailability();
    discFlag &= haDisc.publish(hasSlave());

    return discFlag;
}

bool OTControl::sendCapDiscoveries() {
    if (!dhwControl.sendDiscoveries(OTValue::slaveConfig->hasDHW()))
        return false;

    haDisc.createSwitch(F("Cooling"), Mqtt::TOPIC_COOLINGMODE);
    haDisc.setValueTemplate(mqtt.getValueTemplateBool(Mqtt::VALTMPL_COOLING, STR_STATKEY_CTRLMODE));
    haDisc.setSlaveAvailability();
    if (!haDisc.publish(OTValue::slaveConfig->hasCooling()))
        return false;

    haDisc.createNumber(F("cooling control signal"), Mqtt::TOPIC_COOLINGCTRL);
    haDisc.setMinMax(0, 100, 1);
    haDisc.setUnit(FPSTR(HA_UNIT_PERCENT));
    haDisc.setIcon(F("mdi:snowflake-thermometer"));
    haDisc.setRetain(true);
    haDisc.setSlaveAvailability();
    if (!haDisc.publish(OTValue::slaveConfig->hasCooling(), Mqtt::VALTMPL_COOLING, STR_STATKEY_SETPOINT))
        return false;

    return chcontrol[1].sendDiscoveries(OTValue::slaveConfig->hasCh(1));
}

void OTControl::setDhwCtrlMode(const HADiscovery::ClimateMode mode) {
    dhwControl.setOn(mode != HADiscovery::MODE_OFF);
}

void OTControl::setCoolingMode(const bool on) {
    boilerCtrl.coolOn = on;
}

bool OTControl::isCoolingForced() const {
    return boilerConfig.profile == decltype(boilerConfig)::PROFILE_BLW_MONO_AWHP_11_TR;
}

bool OTControl::repollCapabilities(JsonObject response) {
    if (bypass || !isMaster())
        return false;

    OTValue *capabilities = nullptr;
    if (slaveApp == SLAVEAPP_HEATCOOL)
        capabilities = OTValue::slaveConfig;
    else if (slaveApp == SLAVEAPP_VENT)
        capabilities = OTValue::ventSlaveConfig;

    if (!capabilities || std::find(suppressedMessages.begin(), suppressedMessages.end(),
                                   capabilities->getId()) != suppressedMessages.end())
        return false;

    if (capabilities->isSet()) {
        JsonObject before = response[F("before")].to<JsonObject>();
        const uint16_t word = capabilities->getValue();
        before[F("memberId")] = word & 0xFF;
        before[F("value")] = String(word, HEX);
    }
    capabilities->requestRefresh();

    // Capability answers gate which entities exist, so discovery has to run
    // again once the new values land.
    discFlag = false;
    portal.textAll(F("OT capability re-poll requested"));
    return true;
}

void OTControl::setTurboShift(const double shift, const uint8_t channel) {
    chcontrol[channel].turbo.shift = shift;
}

void OTControl::setTurboDuration(const uint32_t duration, const uint8_t channel) {
    chcontrol[channel].turbo.endTime = time(nullptr) + duration * 60;
}

void OTControl::setCoolingCtrl(const int ctrl) {
    boilerCtrl.coolingCtrl = (uint8_t) constrain(ctrl, 0, 100);
    setCoolingCtrlSetpoint.force();
}

void OTControl::setConfig(JsonObject &config) {
    while (!master.hal.isReady()) {
        master.hal.process();
        yield();
    }
    while (!slave.hal.isReady()) {
        slave.hal.process();
        yield();
    }

    // Firmware 2.59 stored the room-unit port separately and used mode 0
    // for bypass. The removed loopback test mode must not drive a live bus.
    const int savedMode = config[F("otMode")] | static_cast<int>(OTMODE_MASTER_SLAVE);
    OTMode mode = OTMODE_MASTER_SLAVE;
    bool bp = config[F("bypass")] | false;
    if (savedMode == OTMODE_MASTER) {
        const bool legacySlave = !config[F("bypass")].is<bool>() && (config[F("enableSlave")] | false);
        mode = legacySlave ? OTMODE_MASTER_SLAVE : OTMODE_MASTER;
    } else if (savedMode == OTMODE_REPEATER) {
        mode = OTMODE_REPEATER;
    } else if (savedMode != OTMODE_MASTER_SLAVE) {
        bp = true;
    }

    std::vector<OpenThermMessageID> suppressed;
    JsonArray suppressedIds = config[F("suppressedMessages")].as<JsonArray>();
    for (JsonVariant id : suppressedIds)
        suppressed.push_back(static_cast<OpenThermMessageID>(id.as<int>()));

    const bool modeChanged = mode != otMode;
    if (!init || modeChanged || bp != bypass || suppressed != suppressedMessages) {
        suppressedMessages.swap(suppressed);
        bypass = bp;
        setOTMode(mode);
        discFlag = false;
        if (modeChanged) {
            master.resetCounters();
            slave.resetCounters();
        }
    }
    devconfig.masterOvrdEnabled = (otMode == OTMODE_MASTER_SLAVE);

    for (int i=0; i<NUM_HEATCIRCUITS; i++) {
        JsonObject obj = config[FPSTR(STR_CONFKEY_HEATING)][i];
        chcontrol[i].setConfig(obj, init);
    }

    JsonObject ventObj = config[F("vent")];
    ventCtrl.setConfig(ventObj);

    JsonObject boiler = config[F("boiler")];
    dhwControl.setConfig(boiler);

    boilerCtrl.maxModulation = constrain(boiler[F("maxModulation")] | 100, 0, 100);
    statusReqOvl = boiler[F("statusReq")] | 0x0000;
    boilerConfig.otc = boiler[F("otc")] | false;
    boilerCtrl.summerMode = boiler[F("summerMode")] | false;
    boilerCtrl.dhwBlocking = boiler[F("dhwBlocking")] | false;
    boilerCtrl.coolOn = boiler[F("coolOn")] | false;
    // Only default coolingCtrl on first init. Resetting it here would zero the
    // signal on every /config save and every reboot, and the force() below would
    // then write 0% to the boiler, killing active cooling. (init is set to true
    // at the end of this function.)
    if (!init)
        boilerCtrl.coolingCtrl = 0;
    boilerConfig.chOffTemp = constrain(boiler[F("chOffTemp")] | 25.0, 0.0, 40.0);
    boilerConfig.useChOffTemp = boiler[F("useChOffTemp")] | true;
    boilerConfig.ch2AlwaysOn = boiler[F("ch2AlwaysOn")] | false;
    // Unknown or missing profile IDs use normal appliance capability detection.
    const String profileId = boiler[F("applianceProfile")] | "default";
    const auto profile = profileId == "blw-mono-awhp-11-tr"
        ? decltype(boilerConfig)::PROFILE_BLW_MONO_AWHP_11_TR
        : decltype(boilerConfig)::PROFILE_DEFAULT;
    if (profile != boilerConfig.profile) {
        boilerConfig.profile = profile;
        discFlag = false;
        setCoolingCtrlSetpoint.force();
    }
    OTValue::setTexhaustAsFloat(boiler[F("texhaustAsFloat")] | false);

    masterMemberId = config[F("masterMemberId")] | 22;

    slaveApp = (SlaveApplication) ((int) config[F("slaveApp")] | 0);

    for (int i=0; i<NUM_HEATCIRCUITS; i++) {
        setBoilerRequest[i].force();
        setRoomTemp[i].force();
        setRoomSetPoint[i].force();
    }
    setMasterConfigMember.force();
    setMaxModulation.force();
    setProdVersion.force();
    setOTVersion.force();
    setMaxCh.force();
    setOutsideTemp.force();
    setCoolingCtrlSetpoint.force();

    master.hal.setRequestDelay(config[F("otDelay")] | 100);
    master.hal.setResponseTimeout(config[F("otResponseTimeout")] | 1000);

    noDhwSet = config[F("noDhwSet")] | false;

    init = true;
}

void OTControl::setChCtrlMode(const HADiscovery::ClimateMode mode, const uint8_t channel) {
    chcontrol[channel].mode = mode;
    setBoilerRequest[channel].force();
}

void OTControl::setOverrideChOn(const bool ovrd, const uint8_t channel) {
    chcontrol[channel].ovrdOn.active = ovrd;
    setBoilerRequest[channel].force();
}

void OTControl::setOverrideChFlow(const bool ovrd, const uint8_t channel) {
    chcontrol[channel].ovrdTemp.active = ovrd;
    setBoilerRequest[channel].force();
}

void OTControl::setMaxMod(const int mm) {
    // boilerCtrl.maxModulation is a uint8_t, so an unclamped int would wrap:
    // -1 became 255 and 256 became 0.
    boilerCtrl.maxModulation = constrain(mm, 5, 100);
    setMaxModulation.force();
}

void OTControl::setRoomMode(const HADiscovery::ClimateMode mode, const uint8_t channel) {
    chcontrol[channel].setRoomComp(mode);
    setBoilerRequest[channel].force();
}

void OTControl::setChTemp(const double temp, const uint8_t channel, const Sensor::Source src) {
    if (temp == 0)
        chcontrol[channel].setMode(HADiscovery::MODE_AUTO);
    else
        chcontrol[channel].setFlowTemp(temp, src);

    setBoilerRequest[channel].force();
}

void OTControl::setFlowMin(const double flowMin, const uint8_t channel) {
    chcontrol[channel].flowMin = flowMin;
    setBoilerRequest[channel].force();
}

void OTControl::forceFlowCalc(const uint8_t channel) {
    setBoilerRequest[channel].force();
}

bool OTControl::slaveRequest(SlaveRequestStruct &srs) {
    SemMaster sem(2000);
    if (!sem)
        return false;

    unsigned long req = OpenTherm::buildRequest(srs.typeReq, srs.idReq, srs.dataReq);
    if (!sendRequest('T', req))
        return false;
    sem.wait();

    unsigned long resp = master.hal.getLastResponse();
    srs.typeResp = OpenTherm::getMessageType(resp);
    srs.dataResp = resp & 0xFFFF;

    return master.hal.getLastResponseStatus() == OpenThermResponseStatus::SUCCESS && OpenTherm::matches(req, resp);
}
