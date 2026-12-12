#include <Arduino.h>
#include "otvalues.h"
#include "otcontrol.h"
#include "mqtt.h"
#include "sensors.h"
#include "devstatus.h"

struct OTItem {
    OpenThermMessageID id;
    PGM_P name;
    static PGM_P getName(OpenThermMessageID id);
};

using enum OpenThermMessageID;

OTValueStatus* OTValue::status = nullptr;
OTValueSlaveConfigMember* OTValue::slaveConfig = nullptr;
OTValueVentSlaveConfigMember* OTValue::ventSlaveConfig = nullptr;

static const OTItem OTITEMS[] PROGMEM = {
//  ID of message                                   string id for MQTT
    {Status,                    PSTR("status")},
    {TSet,                      PSTR("ch_set_t")},
    {MConfigMMemberIDcode,      PSTR("master_config_member")},
    {SConfigSMemberIDcode,      PSTR("slave_config_member")},
    {RemoteRequest,             PSTR("remote_req")},
    {ASFflags,                  PSTR("fault_flags")},
    {RBPflags,                  PSTR("rp_flags")},
    {CoolingControl,            PSTR("cooling_ctrl")},
    {TsetCH2,                   PSTR("ch_set_t2")},
    {TrOverride,                PSTR("tr_override")},
    {TSP,                       PSTR("num_tsps")},
    {FHBsize,                   PSTR("size_fhb")},
    {MaxRelModLevelSetting,     PSTR("max_rel_mod")},
    {MaxCapacityMinModLevel,    PSTR("max_cap_min_mod")},
    {TrSet,                     PSTR("room_set_t")},
    {RelModLevel,               PSTR("rel_mod")},
    {CHPressure,                PSTR("ch_pressure")},
    {DHWFlowRate,               PSTR("dhw_flow_rate")},
    {DayTime,                   PSTR("day_time")},
    {Date,                      PSTR("date")},
    {Year,                      PSTR("year")},
    {TrSetCH2,                  PSTR("room_set_t2")},
    {Tr,                        PSTR("room_t")},
    {Tboiler,                   PSTR("flow_t")},
    {Tdhw,                      PSTR("dhw_t")},
    {Toutside,                  PSTR("outside_t")},
    {Tret,                      PSTR("return_t")},
    {TflowCH2,                  PSTR("flow_t2")},
    {Tdhw2,                     PSTR("dhw_t2")},
    {Texhaust,                  PSTR("exhaust_t")},
    {TboilerHeatExchanger,      PSTR("boiler_heat_ex_t")},
    {BoilerFanSpeedSetpointAndActual, PSTR("boiler_fan")},
    {FlameCurrent,              PSTR("flame_current")},
    {TrCH2,                     PSTR("room_t2")},
    {TrOverride2,               PSTR("tr_override2")},
    {TdhwSetUBTdhwSetLB,        PSTR("dhw_bounds")},
    {MaxTSetUBMaxTSetLB,        PSTR("ch_bounds")},
    {TdhwSet,                   PSTR("dhw_set_t")},
    {MaxTSet,                   PSTR("max_set_t")},
    {StatusVentilationHeatRecovery, PSTR("vent_status")},
    {Vset,                      PSTR("rel_vent_set")},
    {ASFflagsOEMfaultCodeVentilationHeatRecovery, PSTR("vent_fault_flags")},
    {SConfigSMemberIDCodeVentilationHeatRecovery, PSTR("vent_slave_config_member")},
    {OpenThermVersionVentilationHeatRecovery,   PSTR("vent_ot_version")},
    {VentilationHeatRecoveryVersion,    PSTR("vent_prod_version")},
    {RelVentLevel,              PSTR("rel_vent")},
    {RHexhaust,                 PSTR("rel_hum_exhaust")},
    {CO2exhaust,                PSTR("co2_exhaust")},
    {Tsi,                       PSTR("supply_inlet_t")},
    {Tso,                       PSTR("supply_outlet_t")},
    {Tei,                       PSTR("exhaust_inlet_t")},
    {Teo,                       PSTR("exhaust_outlet_t")},
    {RPMexhaust,                PSTR("exhaust_fan_speed")},
    {RPMsupply,                 PSTR("supply_fan_speed")},
    {Brand,                     PSTR("brand")},
    {BrandVersion,              PSTR("brand_version")},
    {BrandSerialNumber,         PSTR("brand_serial")},
    {PowerCycles,               PSTR("power_cycles")},
    {RemoteOverrideFunction,    PSTR("remote_override_function")},
    {UnsuccessfulBurnerStarts,  PSTR("unsuccessful_burner_starts")},
    {FlameSignalTooLowNumber,   PSTR("num_flame_signal_low")},
    {OEMDiagnosticCode,         PSTR("oem_diag_code")},
    {SuccessfulBurnerStarts,    PSTR("burner_starts")},
    {CHPumpStarts,              PSTR("ch_pump_starts")},
    {DHWPumpValveStarts,        PSTR("dhw_pump_starts")},
    {DHWBurnerStarts,           PSTR("dhw_burner_starts")},
    {BurnerOperationHours,      PSTR("burner_op_hours")},
    {CHPumpOperationHours,      PSTR("chpump_op_hours")},
    {DHWPumpValveOperationHours,PSTR("dhwpump_op_hours")},
    {DHWBurnerOperationHours,   PSTR("dhw_burner_op_hours")},
    {OpenThermVersionMaster,    PSTR("master_ot_version")},
    {OpenThermVersionSlave,     PSTR("slave_ot_version")},
    {MasterVersion,             PSTR("master_prod_version")},
    {SlaveVersion,              PSTR("slave_prod_version")}
};

// Values live for the controller's lifetime. Keep their addresses stable,
// including when the exhaust temperature format changes at runtime.
namespace {
class ExhaustTemperature final : public OTValue {
    void getValue(JsonVariant var) const override {
        if (asFloat)
            var.set(round10(OpenTherm::getFloat(value)));
        else
            var.set(static_cast<int16_t>(value));
    }
public:
    bool asFloat = false;
    ExhaustTemperature() : OTValue(Texhaust, 10, PSTR("exhaust temp.")) {}
};

OTValueSlaveConfigMember applianceConfig{};
OTValueVentSlaveConfigMember ventilationConfig{};
OTValueProductVersion applianceProtocolVersion{OpenThermVersionSlave, 0, PSTR("OT-version slave")};
OTValueProductVersion applianceProductVersion{SlaveVersion, 0, PSTR("productversion slave")};
OTValueStatus slaveStatus{};
OTValueVentStatus slaveVentStatus{};
OTValueCapacityModulation slaveCapacityModulation{};
OTValueTempBounds slaveTdhwSetUBTdhwSetLB{TdhwSetUBTdhwSetLB, PSTR("DHW")};
OTValueTempBounds slaveMaxTSetUBMaxTSetLB{MaxTSetUBMaxTSetLB, PSTR("CH")};
OTValueFloatTemp slaveTrOverride{TrOverride, PSTR("room setpoint override")};
OTValueIFloat slaveRelModLevel{RelModLevel, 5, PSTR("rel. modulation")};
OTValueIFloat slaveCHPressure{CHPressure, 30, PSTR("CH pressure")};
OTValueIFloat slaveDHWFlowRate{DHWFlowRate, 10, PSTR("flow rate")};
OTValueFloatTemp slaveTboiler{Tboiler, PSTR("flow temp.")};
OTValueFloatTemp slaveTflowCH2{TflowCH2, PSTR("flow temp. 2")};
OTValueFloatTemp slaveTdhw{Tdhw, PSTR("DHW temperature")};
OTValueFloatTemp slaveTdhw2{Tdhw2, PSTR("DHW temperature 2")};
OTValueFloatTemp slaveToutside{Toutside, PSTR("outside temp.")};
OTValueFloatTemp slaveTret{Tret, PSTR("return temp.")};
ExhaustTemperature slaveTexhaust{};
OTValueFloatTemp slaveTrOverride2{TrOverride2, PSTR("room setpoint 2 override")};
OTValueProductVersion ventilationProtocolVersion{OpenThermVersionVentilationHeatRecovery, 0, PSTR("OT-version slave")};
OTValueProductVersion ventilationProductVersion{VentilationHeatRecoveryVersion, 0, PSTR("productversion slave")};
OTValueu16 slaveRelVentLevel{RelVentLevel, 10, PSTR("rel. ventilation")};
OTValueu16 slaveRHexhaust{RHexhaust, 10, PSTR("humidity exhaust")};
OTValueu16 slaveCO2exhaust{CO2exhaust, 10, PSTR("CO2 exhaust")};
OTValueFloatTemp slaveTsi{Tsi, PSTR("supply inlet temp.")};
OTValueFloatTemp slaveTso{Tso, PSTR("supply outlet temp.")};
OTValueFloatTemp slaveTei{Tei, PSTR("exhaust inlet temp.")};
OTValueFloatTemp slaveTeo{Teo, PSTR("exhaust outlet temp.")};
OTValueu16 slaveRPMexhaust{RPMexhaust, 10, PSTR("exhaust fan speed")};
OTValueu16 slaveRPMsupply{RPMsupply, 10, PSTR("supply fan speed")};
OTValueu16 slavePowerCycles{PowerCycles, 180, PSTR("power cycles")};
OTValueu16 slaveUnsuccessfulBurnerStarts{UnsuccessfulBurnerStarts, 60, PSTR("failed burnerstarts")};
OTValueu16 slaveFlameSignalTooLowNumber{FlameSignalTooLowNumber, 120, PSTR("Flame sig low")};
OTValueu16 slaveOEMDiagnosticCode{OEMDiagnosticCode, 60, PSTR("OEM diagnostic code")};
OTValueu16 slaveSuccessfulBurnerStarts{SuccessfulBurnerStarts, 120, PSTR("burnerstarts")};
OTValueu16 slaveCHPumpStarts{CHPumpStarts, 60, PSTR("CH pump starts")};
OTValueu16 slaveDHWPumpValveStarts{DHWPumpValveStarts, 60, PSTR("DHW pump starts")};
OTValueu16 slaveDHWBurnerStarts{DHWBurnerStarts, 120, PSTR("DHW burnerstarts")};
OTValueOperatingHours slaveBurnerOperationHours{BurnerOperationHours, PSTR("burner op. hours")};
OTValueOperatingHours slaveCHPumpOperationHours{CHPumpOperationHours, PSTR("DHW pump op. hours")};
OTValueOperatingHours slaveDHWPumpValveOperationHours{DHWPumpValveOperationHours, PSTR("DHW pump/value op. hours")};
OTValueOperatingHours slaveDHWBurnerOperationHours{DHWBurnerOperationHours, PSTR("DHW op. hours")};
OTValueFaultFlags slaveFaultFlags{30};
OTValueRemoteParameter slaveRemoteParameter{};
OTValueRemoteOverrideFunction slaveRemoteOverrideFunction{};
OTValueVentFaultFlags slaveVentFaultFlags{30};
OTValueHeatExchangerTemp slaveHeatExchangerTemp{};
OTValueBoilerFanSpeed slaveBoilerFanSpeed{};
OTValueFlameCurrent slaveFlameCurrent{};
BrandInfo slaveBrand{Brand, PSTR("brand")};
BrandInfo slaveBrandVersion{BrandVersion, PSTR("brand version")};
BrandInfo slaveBrandSerialNumber{BrandSerialNumber, PSTR("brand serial")};
OTValueBufSize slaveTSP{TSP};
OTValueBufSize slaveFHBsize{FHBsize};

OTValueIFloat masterTSet{TSet, -1};
OTValueIFloat masterTsetCH2{TsetCH2, -1};
OTValueIFloat masterTr{Tr, -1};
OTValueIFloat masterTrCH2{TrCH2, -1};
OTValueIFloat masterTrSet{TrSet, -1};
OTValueIFloat masterTrSetCH2{TrSetCH2, -1};
OTValueProductVersion controllerProductVersion{MasterVersion, -1};
OTValueIFloat masterMaxRelModLevelSetting{MaxRelModLevelSetting, -1};
OTValueProductVersion controllerProtocolVersion{OpenThermVersionMaster, -1};
OTValueMasterConfig controllerConfig{};
OTValueIFloat masterTdhwSet{TdhwSet, -1};
OTValueMasterStatus controllerStatus{};
OTValueVentMasterStatus controllerVentStatus{};
OTValueIFloat masterCoolingControl{CoolingControl, -1};
OTValueIFloat masterMaxTSet{MaxTSet, -1};
OTValueDayTime masterDayTime{};
OTValueDate masterDate{};
OTValueu16 masterYear{Year, -1};
OTValueu16 masterVset{Vset, -1};
OTValueIFloat masterToutside{Toutside, -1};

OTValueFloatTemp roomUnitTSet{TSet, PSTR("flow temp. setpoint")};
OTValueFloatTemp roomUnitTsetCH2{TsetCH2, PSTR("flow temp. 2 setpoint")};
OTValueFloatTemp roomUnitTr{Tr, PSTR("room temp.")};
OTValueFloatTemp roomUnitTrCH2{TrCH2, PSTR("room temp. 2")};
OTValueFloatTemp roomUnitTrSet{TrSet, PSTR("room temp. setpoint")};
OTValueFloatTemp roomUnitTrSetCH2{TrSetCH2, PSTR("room temp. 2 setpoint")};
OTValueProductVersion roomUnitMasterVersion{MasterVersion, -1, PSTR("productversion master")};
OTValueIFloat roomUnitMaxRelModLevelSetting{MaxRelModLevelSetting, -1};
OTValueProductVersion roomUnitProtocolVersion{OpenThermVersionMaster, -1, PSTR("OT-version master")};
OTValueMasterConfig roomUnitMasterConfig{};
OTValueFloatTemp roomUnitTdhwSet{TdhwSet, PSTR("DHW setpoint")};
OTValueMasterStatus roomUnitMasterStatus{};
OTValueVentMasterStatus roomUnitVentMasterStatus{};
OTValueIFloat roomUnitCoolingControl{CoolingControl, -1, PSTR("cooling setpoint")};
OTValueIFloat roomUnitMaxTSet{MaxTSet, -1, PSTR("max. CH setpoint")};
}

OTValue *const slaveValues[NUM_SLAVE_VALUES] = {
    &applianceConfig, &ventilationConfig, &applianceProtocolVersion,
    &applianceProductVersion, &slaveStatus, &slaveVentStatus, &slaveCapacityModulation,
    &slaveTdhwSetUBTdhwSetLB, &slaveMaxTSetUBMaxTSetLB, &slaveTrOverride, &slaveRelModLevel,
    &slaveCHPressure, &slaveDHWFlowRate, &slaveTboiler, &slaveTflowCH2, &slaveTdhw, &slaveTdhw2,
    &slaveToutside, &slaveTret, &slaveTexhaust, &slaveTrOverride2,
    &ventilationProtocolVersion, &ventilationProductVersion,
    &slaveRelVentLevel, &slaveRHexhaust, &slaveCO2exhaust, &slaveTsi, &slaveTso, &slaveTei, &slaveTeo,
    &slaveRPMexhaust, &slaveRPMsupply, &slavePowerCycles, &slaveUnsuccessfulBurnerStarts,
    &slaveFlameSignalTooLowNumber, &slaveOEMDiagnosticCode, &slaveSuccessfulBurnerStarts,
    &slaveCHPumpStarts, &slaveDHWPumpValveStarts, &slaveDHWBurnerStarts, &slaveBurnerOperationHours,
    &slaveCHPumpOperationHours, &slaveDHWPumpValveOperationHours, &slaveDHWBurnerOperationHours,
    &slaveFaultFlags, &slaveRemoteParameter, &slaveRemoteOverrideFunction, &slaveVentFaultFlags,
    &slaveHeatExchangerTemp, &slaveBoilerFanSpeed, &slaveFlameCurrent, &slaveBrand, &slaveBrandVersion,
    &slaveBrandSerialNumber, &slaveTSP, &slaveFHBsize,
};

OTValue *const masterValues[NUM_MASTER_VALUES] = {
    &masterTSet, &masterTsetCH2, &masterTr, &masterTrCH2, &masterTrSet, &masterTrSetCH2,
    &controllerProductVersion, &masterMaxRelModLevelSetting, &controllerProtocolVersion,
    &controllerConfig, &masterTdhwSet, &controllerStatus, &controllerVentStatus,
    &masterCoolingControl, &masterMaxTSet, &masterDayTime, &masterDate, &masterYear, &masterVset,
    &masterToutside,
};

OTValue *const roomUnitValues[NUM_ROOM_UNIT_VALUES] = {
    &roomUnitTSet, &roomUnitTsetCH2, &roomUnitTr, &roomUnitTrCH2, &roomUnitTrSet, &roomUnitTrSetCH2,
    &roomUnitMasterVersion, &roomUnitMaxRelModLevelSetting, &roomUnitProtocolVersion,
    &roomUnitMasterConfig, &roomUnitTdhwSet, &roomUnitMasterStatus, &roomUnitVentMasterStatus,
    &roomUnitCoolingControl, &roomUnitMaxTSet,
};

const char* getOTname(OpenThermMessageID id) {
    return OTItem::getName(id);
}

PGM_P OTItem::getName(OpenThermMessageID id) {
    for (int i=0; i<sizeof(OTITEMS) / sizeof(OTITEMS[0]); i++)
        if (OTITEMS[i].id == id)
            return OTITEMS[i].name;
    return nullptr;
}

/**
 * @param interval -1: never query. 0: only query once. >0: query every interval seconds
 */
OTValue::OTValue(const OpenThermMessageID id, const int interval, PGM_P haName):
        interval(interval),
        id(id),
        value(0),
        enabled(true),
        discFlag(false),
        setFlag(false),
        numSet(0),
        lastMsgResult(OpenThermMessageType::RESERVED),
        haName(haName),
        entityCategory(nullptr) {
}

template<size_t N>
static OTValue *findValue(OTValue *const (&values)[N], OpenThermMessageID id) {
    for (auto *item : values)
        if (item->getId() == id)
            return item;
    return nullptr;
}

OTValue* OTValue::getSlaveValue(OpenThermMessageID id) {
    return findValue(slaveValues, id);
}

OTValue* OTValue::getSlaveValue(const String otname) {
    for (int i=0; i<sizeof(OTITEMS) / sizeof(OTITEMS[0]); i++)
        if (otname == OTITEMS[i].name)
            return getSlaveValue(OTITEMS[i].id);
    return nullptr;
}

OTValue* OTValue::getMasterValue(OpenThermMessageID id) {
    return findValue(masterValues, id);
}

OTValue* OTValue::getRoomUnitValue(OpenThermMessageID id) {
    return findValue(roomUnitValues, id);
}

void OTValue::setTexhaustAsFloat(bool asFloat) {
    slaveTexhaust.asFloat = asFloat;
}

bool OTValue::process() {
    if (!enabled || !poll.due(millis(), interval, isSet()))
        return false;

    const auto request = OpenTherm::buildRequest(OpenThermMessageType::READ_DATA, id, readPayload());
    if (!otcontrol.sendRequest('T', request))
        return false;
    poll.sent(millis());
    return true;
}

OpenThermMessageID OTValue::getId() const {
    return id;
}

bool OTValue::isSet() const {
    return setFlag;
}

bool OTValue::isSet(const OpenThermMessageID id) {
    OTValue* val = getSlaveValue(id);
    return val ? val->isSet() : false;
}

bool OTValue::sendDiscovery() {
    const char *name = getName();

    if (name == nullptr)
        return false;

    String sName = FPSTR(name);
    String sHaName;

    if (haName != nullptr)
        sHaName = FPSTR(haName);

    if (isRoomunitValue()) {
        sName += F("_ru");
        sHaName += F(" roomunit");
    }

/* missing discoveries:
    {OpenThermMessageID::DayTime,                   PSTR("day_time")},
    {OpenThermMessageID::Date,                      PSTR("date")},
    {OpenThermMessageID::Year,                      PSTR("year")},
    {OpenThermMessageID::Vset,                      PSTR("rel_vent_set")},
    {OpenThermMessageID::RemoteOverrideFunction,    PSTR("remote_override_function")},
*/
    if (haName != nullptr) {
        haDisc.createSensor(sHaName, sName);
    }

    switch (id) {
    case CO2exhaust:
        haDisc.setUnit(FPSTR(HA_UNIT_PPM));
        haDisc.setDeviceClass(FPSTR(HA_DEVICE_CLASS_CARBON_DIOXIDE));
        break;

    case RelModLevel:
        haDisc.createPowerFactorSensor(sHaName, sName);
        break;

    case CHPressure:
        haDisc.createPressureSensor(sHaName, sName);
        break;

    case RelVentLevel:
        break;

    case RHexhaust:
        haDisc.setDeviceClass(FPSTR(HA_DEVICE_CLASS_HUMIDITY));
        haDisc.setUnit(FPSTR(HA_UNIT_PERCENT));
        break;

    case RPMexhaust:
        haDisc.setUnit(FPSTR(HA_UNIT_RPM));
        break;

    case RPMsupply:
        haDisc.setUnit(FPSTR(HA_UNIT_RPM));
        break;

    case TSet:
        haDisc.createTempSensor(F("flow set temp."), sName);
        break;

    case TsetCH2:
        haDisc.createTempSensor(F("flow set temp. 2"), sName);
        break;

    case Texhaust:
        haDisc.createTempSensor(sHaName, sName);
        break;

    case DHWFlowRate:
        haDisc.setUnit(FPSTR(HA_UNIT_L_MIN));
        haDisc.setDeviceClass(FPSTR(HA_DEVICE_CLASS_VOLUME_FLOW_RATE));
        break;

    default:
        if (haName == nullptr) {
            return false;
        }
    }

    return sendDiscovery("");
}

bool OTValue::isSlaveValue() const {
    return getSlaveValue(id) == this;
}

bool OTValue::isMasterValue() const {
    return getMasterValue(id) == this;
}

bool OTValue::isRoomunitValue() const {
    return getRoomUnitValue(id) == this;
}

Mqtt::ValueTemplateType OTValue::getValueTemplateType() const {
    if (isSlaveValue())
        return Mqtt::VALTMPL_SLAVE;
    else if (isMasterValue())
        return Mqtt::VALTMPL_MASTER;
    else if (isRoomunitValue())
        return Mqtt::VALTMPL_ROOMUNIT;
    else
        return Mqtt::VALTMPL_NONE;
}

void OTValue::setAvailability() {
    if (isSlaveValue())
        haDisc.setSlaveAvailability();
    else if (isRoomunitValue())
        haDisc.setRoomunitAvailability();
}

bool OTValue::stepNumSet(const bool inc) {
    if (inc) {
        if ((numSet < INT32_MAX) && (numSet >= 0))
            numSet++;
        else
            numSet = 1;
    } else {
        if (numSet <= 0) {
            numSet--;
        }
    }
    return numSet > -3;
}

String OTValue::makeEntityId(PGM_P field) {
    String id = FPSTR(getName());
    if (field != nullptr) {
        id += "_";
        id += FPSTR(field);
    }
    return id;
}

bool OTValue::sendDiscovery(String field) {
    String fn = FPSTR(getName());
    if (!field.isEmpty()) {
        fn += '.';
        fn += field;
    }

    Mqtt::ValueTemplateType vt = getValueTemplateType();
    if (vt == Mqtt::VALTMPL_NONE)
        return haDisc.publish(false);

    setAvailability();

    if (interval == 0)
        haDisc.setStateClass("");

    return haDisc.publish(enabled, vt, fn.c_str());
}

void OTValue::refreshDisc() {
    discFlag = false;
    if (isSet() && enabled)
        discFlag = sendDiscovery();
}

const char* OTValue::getName() const {
    return OTItem::getName(id);
}

bool OTValue::isDataMessage(const OpenThermMessageID id, const OpenThermMessageType ty) {
    if ((ty == OpenThermMessageType::READ_ACK) || (ty == OpenThermMessageType::WRITE_DATA))
        return true;

    if ( (id == OpenThermMessageID::Status) || (id == OpenThermMessageID::StatusSolarStorage) || (id == OpenThermMessageID::StatusVentilationHeatRecovery) )
        return (ty == OpenThermMessageType::READ_DATA);

    return false;
}

bool OTValue::isDataMessage(const OpenThermMessageType mt) const {
    return isDataMessage(id, mt);
}

void OTValue::setValue(const OpenThermMessageType ty, const uint16_t val) {
    bool disc = false;

    if (ty == OpenThermMessageType::DATA_INVALID) {
        // The ID exists. Invalidate the sample without disabling future reads.
        lastMsgResult = ty;
        setFlag = false;
        return;
    }
    if (isDataMessage(ty)) {
        value = val;
        setFlag = true;
        if (!enabled)
            discFlag = false;
        enabled = true;
        disc = true;
        if (ty != OpenThermMessageType::WRITE)
            stepNumSet(true);
    }

    // only save msgresult when message is a reply
    if ( (ty != OpenThermMessageType::WRITE_DATA) && (ty != OpenThermMessageType::READ_DATA) ) {
        lastMsgResult = ty;
        if (!isDataMessage(ty) && (numSet <= 0)) {
            if (!stepNumSet(false)) {
                enabled = false;
                disc = true;
            }
        }
    }

    if (disc && !discFlag && !isMasterValue())
        discFlag = sendDiscovery();
}

void OTValue::setMsgResult(const OpenThermMessageType ty) {
    /* this is called on:
     - a received response from a connected slave (boiler, ...) if it is a mastervalue (reply to write-messages like room_t, room_set_t, outside_t, ...)
     - a sent response to a connected master (roomunit)
    */
    lastMsgResult = ty;
    if (id == CoolingControl && isMasterValue()) {
        enabled = enabled && OTProtocol::CoolingWrites::record(ty, numSet);
        return;
    }

    switch (ty) {
        case OpenThermMessageType::UNKNOWN_DATA_ID:
            if (!stepNumSet(false))
                enabled = false;
            break;
        case OpenThermMessageType::WRITE_ACK:
            stepNumSet(true);
            break;
        default:
            break;
    }
}

uint16_t OTValue::getValue() {
    return value;
}

void OTValue::init(const bool enabled) {
    this->enabled = enabled;
    poll = {};
    numSet = 0;
    setFlag = false;
}

bool OTValue::isEnabled() const {
    return enabled;
}

bool OTValue::retryCoolingWrite() {
    if (id != CoolingControl || !OTProtocol::CoolingWrites::retryable(enabled, numSet))
        return false;
    requestRefresh();
    return true;
}

void OTValue::requestRefresh() {
    init(true);
    discFlag = false;
}

void OTValue::getJson(JsonObject &obj, const bool addResult) const {
    if (enabled) {
        JsonVariant var = obj[FPSTR(getName())].to<JsonVariant>();
        if (!isSet()) {
            var.set(nullptr);
            return;
        }

        if (addResult) {
            var[F("result")] = (lastMsgResult == OpenThermMessageType::WRITE_ACK) || (lastMsgResult == OpenThermMessageType::READ_ACK);
            var = var[F("data")].to<JsonVariant>();
        }
        getValue(var);
    }
}

void OTValue::getStatus(JsonObject &obj) const {
    JsonObject stat = obj[FPSTR(getName())].to<JsonObject>();

    stat[F("id")] = (int) id;
    stat[F("enabled")] = enabled;
    stat[F("lastMsgResult")] = (int) lastMsgResult;
    stat[F("numSet")] = numSet;
    if (isSet()) {
        stat[F("value")] = String(value, HEX);
        stat[F("disc")] = discFlag;
    }
}

OTValueu16::OTValueu16(const OpenThermMessageID id, const int interval, PGM_P haName):
        OTValue(id, interval, haName) {
}

void OTValueu16::getValue(JsonVariant var) const {
    var.set<unsigned int>(value);
}


OTValueBufSize::OTValueBufSize(const OpenThermMessageID id):
        OTValue(id, 0) {
}

void OTValueBufSize::getValue(JsonVariant var) const {
    var.set<unsigned int>(value >> 8);
}


OTValueOperatingHours::OTValueOperatingHours(const OpenThermMessageID id, PGM_P haName):
        OTValueu16(id, 300, haName) {
}

bool OTValueOperatingHours::sendDiscovery() {
    haDisc.createHourDuration(FPSTR(haName), FPSTR(getName()));
    return OTValue::sendDiscovery("");
}


OTValueIFloat::OTValueIFloat(const OpenThermMessageID id, const int interval, PGM_P haName):
        OTValue(id, interval, haName) {
}

void OTValueIFloat::getValue(JsonVariant var) const {
    var.set<double>(getValue());
}

double OTValueIFloat::getValue() const {
    return round10(OpenTherm::getFloat(value));
}

OTValueFloatTemp::OTValueFloatTemp(const OpenThermMessageID id, PGM_P haName):
        OTValueIFloat(id, 10, haName) {
}

bool OTValueFloatTemp::sendDiscovery() {
    String sName = FPSTR(haName);
    String sId = FPSTR(getName());

    if (isRoomunitValue()) {
        sId += F("_ru");
        sName += F(" roomunit");
    }

    haDisc.createTempSensor(sName, sId);
    return OTValue::sendDiscovery("");
}


OTValueFlags::OTValueFlags(const OpenThermMessageID id, const int interval, const Flag *flagtable, const uint8_t numFlags):
        OTValue(id, interval),
        numFlags(numFlags),
        flagTable(flagtable) {
}

void OTValueFlags::getValue(JsonVariant var) const {
    var[F("value")] = String(value, HEX);
    for (uint8_t i=0; i<numFlags; i++)
        var[FPSTR(flagTable[i].field)] = (bool) (value & (1<<flagTable[i].bit));
}

bool OTValueFlags::sendDiscFlag(const Flag *flag, const bool enb)  {
    if (flag->discName == nullptr)
        return true;

    String sName = flag->discName;
    String sId = FPSTR(flag->field);

    if (isRoomunitValue()) {
        sName += F(" roomunit");
        sId += F("_ru");
    }

    String dc;
    if (flag->haDevClass != nullptr)
        dc = FPSTR(flag->haDevClass);

    haDisc.createBinarySensor(sName, sId, dc);
    String fn = getName();
    fn += '.';
    fn += FPSTR(flag->field);

    Mqtt::ValueTemplateType vt = getValueTemplateType();
    if (vt == Mqtt::VALTMPL_NONE)
        return haDisc.publish(false);

    String valTmpl = mqtt.getValueTemplateBool(vt, fn.c_str());
    haDisc.setValueTemplate(valTmpl);

    setAvailability();
    haDisc.setEntityCategory(entityCategory);
    return haDisc.publish(enb);
};

bool OTValueFlags::sendDiscovery() {
    for (uint8_t i=0; i<numFlags; i++) {
        if (!sendDiscFlag(&flagTable[i], enabled))
            return false;
    }
    return true;
}

bool OTValueFlags::hasBitSet(const uint8_t bit) const {
    return (value & (1<<bit)) != 0;
}


OTValueStatus::OTValueStatus():
        OTValueFlags(Status, -1, flags, sizeof(flags) / sizeof(flags[0])) {
    OTValue::status = this;
    enabled = true;
}

bool OTValueStatus::getChActive(const uint8_t channel) const{
    return isSet() ? ((value & (1<<((channel == 0) ? BIT_CH_MODE : BIT_CH2_MODE))) != 0) : false;
}

bool OTValueStatus::getFlame() const {
    return isSet() ? ((value & (1<<BIT_FLAME)) != 0) : false;
}

bool OTValueStatus::getDhwActive() const {
    return isSet() ? ((value & (1<<BIT_DHW_MODE)) != 0) : false;
}

bool OTValueStatus::getCoolingActive() const {
    return isSet() ? ((value & (1<<BIT_COOLING)) != 0) : false;
}

void OTValueStatus::getValue(JsonVariant var) const {
    OTValueFlags::getValue(var);

    if (slaveConfig->isSet()) {
        if (!slaveConfig->hasDHW())
            var.remove(PSTR(DHW_MODE));

        if (!slaveConfig->hasCh(1))
            var.remove(PSTR(CH2_MODE));

        if (!slaveConfig->hasCooling())
            var.remove(PSTR(COOLING));
    }
}

bool OTValueStatus::sendDiscovery() {
    if (!slaveConfig->isSet())
        return false;

    for (uint8_t i=0; i<numFlags; i++) {
        bool enb = enabled;
        switch (flagTable[i].bit){
        case BIT_CH2_MODE:
            enb &= slaveConfig->hasCh(1);
            break;

        case BIT_DHW_MODE:
            enb &= slaveConfig->hasDHW();
            break;

        case BIT_COOLING:
            enb &= slaveConfig->hasCooling();
            break;

        default:
            break;
        }

        if (!sendDiscFlag(&flagTable[i], enb))
            return false;
    }
    return true;
}


OTValueMasterStatus::OTValueMasterStatus():
        OTValueFlags(Status, -1, flags, sizeof(flags) / sizeof(flags[0])) {
}

bool OTValueMasterStatus::sendDiscovery() {
    for (uint8_t i=0; i<numFlags; i++) {
        bool enb = enabled;
        switch (flagTable[i].bit) {
        case BIT_DHW_ENABLE:
            enb &= slaveConfig->hasDHW();
            break;

        case BIT_COOLING_ENABLE:
            enb &= slaveConfig->hasCooling();
            break;

        case BIT_CH2_ENABLE:
            enb &= slaveConfig->hasCh(1);
            break;

        case BIT_DHW_BLOCKING:
            enb &= slaveConfig->hasDHW();
            break;

        default:
            break;
        }

        if (!sendDiscFlag(&flagTable[i], enb))
            return false;
    }
    return true;
}

void OTValueMasterStatus::getValue(JsonVariant var) const {
    OTValueFlags::getValue(var);

    if (slaveConfig->isSet()) {
        if (!slaveConfig->hasDHW())
            var.remove(PSTR(DHW_ENABLE));

        if (!slaveConfig->hasCh(1))
            var.remove(PSTR(CH2_ENABLE));

        if (!slaveConfig->hasCooling())
            var.remove(PSTR(COOLING_ENABLE));
    }
}


OTValueVentStatus::OTValueVentStatus():
        OTValueFlags(StatusVentilationHeatRecovery, -1, flags, sizeof(flags) / sizeof(flags[0])) {
    enabled = true;
}


OTValueVentMasterStatus::OTValueVentMasterStatus():
        OTValueFlags(StatusVentilationHeatRecovery, -1, flags, sizeof(flags) / sizeof(flags[0])) {
}

bool OTValueVentMasterStatus::sendDiscovery() {
    return true;
}


OTValueConfigMember::OTValueConfigMember(const OpenThermMessageID id, const int interval, const Flag *flagtable, const uint8_t numFlags):
        OTValueFlags(id, interval, flagtable, numFlags) {
}

void OTValueConfigMember::getValue(JsonVariant var) const {
    OTValueFlags::getValue(var);
    var[FPSTR(KEY_MEMBERID)] = value & 0xFF;
}

bool OTValueConfigMember::sendValueDiscoveries(const String &memberSensorName, const String &memberSensorId) {
    haDisc.createSensor(memberSensorName, memberSensorId);
    if (!OTValue::sendDiscovery(FPSTR(KEY_MEMBERID)))
        return false;

    if (!OTValueFlags::sendDiscovery())
        return false;

    return true;
}



OTValueSlaveConfigMember::OTValueSlaveConfigMember():
        OTValueConfigMember(SConfigSMemberIDcode, 30, flags, sizeof(flags) / sizeof(flags[0])) {
    entityCategory = HA_ENTITY_CATEGORY_DIAGNOSTIC;
    slaveConfig = this;
}

void OTValueSlaveConfigMember::setValue(const OpenThermMessageType ty, const uint16_t val) {
    reportReceived = ty == OpenThermMessageType::READ_ACK;
    const bool changed = reportReceived && (!isSet() || value != val);
    if (reportReceived)
        lastReport = millis();
    if (changed)
        discFlag = false;

    OTValue::setValue(ty, val);
    if (changed) {
        OTValue::status->refreshDisc();
        OTValue::getMasterValue(Status)->refreshDisc();
        OTValue::getRoomUnitValue(Status)->refreshDisc();
    }
}

bool OTValueSlaveConfigMember::hasFreshReport() const {
    return isSet() && reportReceived && (millis() - lastReport < 90000UL);
}

bool OTValueSlaveConfigMember::reportsCooling() const {
    return isSet() && hasBitSet(BIT_COOLING_CONFIG);
}

bool OTValueSlaveConfigMember::hasDHW() const {
    return hasBitSet(BIT_DHW_PRESENT);
}

bool OTValueSlaveConfigMember::hasCh(const uint8_t ch) const {
    if (ch == 1)
        return hasBitSet(BIT_CH2_PRESENT);
    else
        return true;
}

bool OTValueSlaveConfigMember::hasCooling() const {
    return otcontrol.profile().hasCooling(reportsCooling());
}

bool OTValueSlaveConfigMember::sendDiscovery() {
    if (!OTValueConfigMember::sendValueDiscoveries(F("slave member ID"), F("slave_member_id")))
        return false;

    if (!otcontrol.sendCapDiscoveries())
        return false;
    return true;
}


OTValueVentSlaveConfigMember::OTValueVentSlaveConfigMember():
        OTValueConfigMember(SConfigSMemberIDCodeVentilationHeatRecovery, 0, flags, sizeof(flags) / sizeof(flags[0])) {
    entityCategory = HA_ENTITY_CATEGORY_DIAGNOSTIC;
    ventSlaveConfig = this;
}

bool OTValueVentSlaveConfigMember::sendDiscovery() {
    if (!OTValueConfigMember::sendValueDiscoveries(F("vent member ID"), F("vent_member_id")))
        return false;

    if (!otcontrol.ventCtrl.sendCapDiscoveries())
        return false;

    return true;
}

bool OTValueVentSlaveConfigMember::isHeatRecovery() const {
    return hasBitSet(BIT_TYPE);
}

bool OTValueVentSlaveConfigMember::hasBypass() const {
    return hasBitSet(BIT_BYPASS);
}

bool OTValueVentSlaveConfigMember::hasVarSpeedControl() const {
    return hasBitSet(BIT_SPEED_CONTROL);
}


OTValueASFFlags::OTValueASFFlags(const OpenThermMessageID id, const int interval, const Flag *flagtable, const uint8_t numFlags):
        OTValueFlags(id, interval, flagtable, numFlags) {
}

void OTValueASFFlags::getValue(JsonVariant var) const {
    OTValueFlags::getValue(var);
    var[PSTR(KEY_OEM_FAULT_CODE)] = value & 0xFF;
}

bool OTValueASFFlags::sendValueDiscoveries(const String &oemFaultSensorName, const String &oemFaultSensorId) {
    if (!OTValueFlags::sendDiscovery())
        return false;

    haDisc.createSensor(oemFaultSensorName, oemFaultSensorId);
    return OTValue::sendDiscovery(PSTR(KEY_OEM_FAULT_CODE));
}


OTValueFaultFlags::OTValueFaultFlags(const int interval):
        OTValueASFFlags(ASFflags, interval, flags, sizeof(flags) / sizeof(flags[0])) {
}

bool OTValueFaultFlags::sendDiscovery() {
    return OTValueASFFlags::sendValueDiscoveries(F("OEM fault code"), F("heat_oem_fault_code"));
}


OTValueVentFaultFlags::OTValueVentFaultFlags(const int interval):
        OTValueASFFlags(ASFflagsOEMfaultCodeVentilationHeatRecovery, interval, flags, sizeof(flags) / sizeof(flags[0])) {
}

bool OTValueVentFaultFlags::sendDiscovery() {
    return OTValueASFFlags::sendValueDiscoveries(F("OEM fault code"), F("vent_oem_fault_code"));
}


OTValueProductVersion::OTValueProductVersion(const OpenThermMessageID id, const int interval, PGM_P haName):
        OTValue(id, interval, haName) {
    entityCategory = HA_ENTITY_CATEGORY_DIAGNOSTIC;
}

bool OTValueProductVersion::sendDiscovery() {
    haDisc.createSensor(FPSTR(haName), FPSTR(getName()));
    haDisc.setStateClass("");
    return OTValue::sendDiscovery("");
}

void OTValueProductVersion::getValue(JsonVariant var) const {
    if (id == OpenThermVersionMaster || id == OpenThermVersionSlave) {
        var.set(String(OpenTherm::getFloat(value), 1));
        return;
    }
    String v = String(value >> 8);
    v += '.';
    v += String(value & 0xFF);
    var.set<String>(v);
}


OTValueCapacityModulation::OTValueCapacityModulation():
        OTValue(MaxCapacityMinModLevel, 0) {
}

bool OTValueCapacityModulation::sendDiscovery() {
    haDisc.createSensor(F("Max. capacity"), FPSTR(MAX_CAPACITY));
    haDisc.setDeviceClass(F("power"));
    haDisc.setUnit(F("kW"));
    if (!OTValue::sendDiscovery(FPSTR(MAX_CAPACITY)))
        return false;
    haDisc.createSensor(F("Min. modulation"), FPSTR(MIN_MODULATION));
    haDisc.setUnit(FPSTR(HA_UNIT_PERCENT));
    return OTValue::sendDiscovery(FPSTR(MIN_MODULATION));
}

void OTValueCapacityModulation::getValue(JsonVariant var) const {
    var[PSTR(MAX_CAPACITY)] = value >> 8;
    var[PSTR(MIN_MODULATION)] = value & 0xFF;
}

OTValueTempBounds::OTValueTempBounds(const OpenThermMessageID id, const char *namePrefix):
        OTValue(id, 0),
        namePrefix(namePrefix) {
}

void OTValueTempBounds::getValue(JsonVariant var) const {
    var[PSTR(STRMAX)] = value >> 8;
    var[PSTR(STRMIN)] = value & 0xFF;
}

bool OTValueTempBounds::sendDiscovery() {
    String name = FPSTR(namePrefix);
    name += F(" max. temp.");
    haDisc.createTempSensor(name, makeEntityId(STRMAX));
    if (!OTValue::sendDiscovery(FPSTR(STRMAX)))
        return false;

    name = FPSTR(namePrefix);
    name += F(" min. temp.");
    haDisc.createTempSensor(name, makeEntityId(STRMIN));
    return OTValue::sendDiscovery(FPSTR(STRMIN));
}


OTValueMasterConfig::OTValueMasterConfig():
        OTValueConfigMember(MConfigMMemberIDcode, -1, flags, sizeof(flags) / sizeof(flags[0])) {
}

bool OTValueMasterConfig::sendDiscovery() {
    return true;
}


OTValueRemoteParameter::OTValueRemoteParameter():
        OTValueFlags(RBPflags, 0, flags, sizeof(flags) / sizeof(flags[0])) {
}


OTValueRemoteOverrideFunction::OTValueRemoteOverrideFunction():
        OTValueFlags(RemoteOverrideFunction, 0, flags, sizeof(flags) / sizeof(flags[0])) {
}

bool OTValueRemoteOverrideFunction::sendDiscovery() {
    return true;
}

OTValueDayTime::OTValueDayTime():
        OTValue(DayTime, 0) {
}

void OTValueDayTime::getValue(JsonVariant var) const {
    var[F("dayOfWeek")] = (value >> 13) & 0x07;
    var[F("hour")] = (value >> 8) & 0x1F;
    var[F("minute")] = value & 0xFF;
}

bool OTValueDayTime::sendDiscovery() {
    return true;
}


OTValueDate::OTValueDate():
        OTValue(Date, 0) {
}

void OTValueDate::getValue(JsonVariant var) const {
    var[F("month")] = (value >> 8);
    var[F("day")] = value & 0xFF;
}

bool OTValueDate::sendDiscovery() {
    return true;
}


OTValueHeatExchangerTemp::OTValueHeatExchangerTemp():
        OTValueIFloat(TboilerHeatExchanger, 30) {
}

bool OTValueHeatExchangerTemp::sendDiscovery() {
    haDisc.createTempSensor(F("Heat exchange temp."), FPSTR(getName()));
    return OTValue::sendDiscovery("");
}


OTValueBoilerFanSpeed::OTValueBoilerFanSpeed():
        OTValue(BoilerFanSpeedSetpointAndActual, 30) {
}

void OTValueBoilerFanSpeed::getValue(JsonVariant var) const {
    var[PSTR(SETPOINT)] = value >> 8;
    var[PSTR(ACTUAL)] = value & 0xFF;
}

bool OTValueBoilerFanSpeed::sendDiscovery() {
    haDisc.createSensor(F("Boiler fan speed setpoint"), makeEntityId(SETPOINT));
    haDisc.setUnit(FPSTR(HA_UNIT_HZ));
    String field = FPSTR(getName());
    if (!OTValue::sendDiscovery(FPSTR(SETPOINT)))
        return false;

    haDisc.createSensor(F("Boiler fan speed actual"), makeEntityId(ACTUAL));
    haDisc.setUnit(FPSTR(HA_UNIT_HZ));
    return OTValue::sendDiscovery(FPSTR(ACTUAL));
}


OTValueFlameCurrent::OTValueFlameCurrent():
        OTValueIFloat(FlameCurrent, 30, PSTR("Flame current")) {
}

bool OTValueFlameCurrent::sendDiscovery() {
    haDisc.createSensor(FPSTR(haName), FPSTR(getName()));
    haDisc.setUnit(F("μA"));
    haDisc.setDeviceClass(FPSTR(HA_DEVICE_CLASS_CURRENT));
    return OTValue::sendDiscovery("");
}


BrandInfo::BrandInfo(const OpenThermMessageID id, const char *name):
        OTValue(id, 0, name) {
    buf[0] = 0;
}

void BrandInfo::init(const bool enabled) {
    OTValue::init(enabled);
    buf[0] = 0;
}

uint16_t BrandInfo::readPayload() const {
    return strlen(buf) << 8;
}

void BrandInfo::setValue(const OpenThermMessageType ty, const uint16_t val) {
    lastMsgResult = ty;
    if (ty == OpenThermMessageType::DATA_INVALID)
        return;
    numSet++;

    if (ty == OpenThermMessageType::READ_ACK) {
        poll = {}; // next character is a new request
        value = val;
        if (strlen(buf) >= sizeof(buf) - 1) {
            setFlag = true;
            return;
        }
        buf[strlen(buf) + 1] = 0;
        buf[strlen(buf)] = val & 0xFF;
        if ( (strlen(buf) == (val >> 8)) || ((val & 0xFF) == 0) )
            setFlag = true;
    }
    else {
        setFlag = (strlen(buf) > 0);
        enabled = setFlag;
    }

    if ((isSet() || !enabled) && !discFlag)
        discFlag = sendDiscovery();
}

void BrandInfo::getValue(JsonVariant var) const {
    var.set<String>(buf);
}
