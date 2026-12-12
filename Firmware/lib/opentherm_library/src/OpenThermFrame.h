// OpenTherm wire format, derived from Ihor Melnyk's MIT-licensed OpenTherm library.
#pragma once

#include <stdint.h>
#include <bit>
#include <cmath>

enum class OpenThermResponseStatus : uint8_t
{
    NONE,
    SUCCESS,
    INVALID,
    TIMEOUT
};

enum class OpenThermMessageType : uint8_t
{
    /*  Master to Slave */
    READ_DATA = 0b000,
    READ = READ_DATA, // for backwared compatibility
    WRITE_DATA = 0b001,
    WRITE = WRITE_DATA, // for backwared compatibility
    INVALID_DATA = 0b010,
    RESERVED = 0b011,
    /* Slave to Master */
    READ_ACK = 0b100,
    WRITE_ACK = 0b101,
    DATA_INVALID = 0b110,
    UNKNOWN_DATA_ID = 0b111
};

typedef OpenThermMessageType OpenThermRequestType; // for backwared compatibility

enum class OpenThermMessageID : uint8_t
{
    Status                                       = 0, // flag8/flag8  Master and Slave Status flags.
    TSet                                         = 1, // f8.8    Control Setpoint i.e.CH water temperature Setpoint(°C)
    MConfigMMemberIDcode                         = 2, // flag8/u8  Master Configuration Flags / Master MemberID Code
    SConfigSMemberIDcode                         = 3, // flag8/u8  Slave Configuration Flags / Slave MemberID Code
    RemoteRequest                                = 4, // u8/u8     Remote Request
    ASFflags                                     = 5, // flag8/u8  Application - specific fault flags and OEM fault code
    RBPflags                                     = 6, // flag8/flag8   Remote boiler parameter transfer - enable & read / write flags
    CoolingControl                               = 7, // f8.8    Cooling control signal(%)
    TsetCH2                                      = 8, // f8.8    Control Setpoint for 2e CH circuit(°C)
    TrOverride                                   = 9, // f8.8    Remote override room Setpoint
    TSP                                         = 10, // u8/u8     Number of Transparent - Slave - Parameters supported by slave
    TSPindexTSPvalue                            = 11, // u8/u8     Index number / Value of referred - to transparent slave parameter.
    FHBsize                                     = 12, // u8/u8     Size of Fault - History - Buffer supported by slave
    FHBindexFHBvalue                            = 13, // u8/u8     Index number / Value of referred - to fault - history buffer entry.
    MaxRelModLevelSetting                       = 14, // f8.8    Maximum relative modulation level setting(%)
    MaxCapacityMinModLevel                      = 15, // u8/u8     Maximum boiler capacity(kW) / Minimum boiler modulation level(%)
    TrSet                                       = 16, // f8.8    Room Setpoint(°C)
    RelModLevel                                 = 17, // f8.8    Relative Modulation Level(%)
    CHPressure                                  = 18, // f8.8    Water pressure in CH circuit(bar)
    DHWFlowRate                                 = 19, // f8.8    Water flow rate in DHW circuit. (litres / minute)
    DayTime                                     = 20, // special/u8    Day of Week and Time of Day
    Date                                        = 21, // u8/u8     Calendar date
    Year                                        = 22, // u16     Calendar year
    TrSetCH2                                    = 23, // f8.8    Room Setpoint for 2nd CH circuit(°C)
    Tr                                          = 24, // f8.8    Room temperature(°C)
    Tboiler                                     = 25, // f8.8    Boiler flow water temperature(°C)
    Tdhw                                        = 26, // f8.8    DHW temperature(°C)
    Toutside                                    = 27, // f8.8    Outside temperature(°C)
    Tret                                        = 28, // f8.8    Return water temperature(°C)
    Tstorage                                    = 29, // f8.8    Solar storage temperature(°C)
    Tcollector                                  = 30, // f8.8    Solar collector temperature(°C)
    TflowCH2                                    = 31, // f8.8    Flow water temperature CH2 circuit(°C)
    Tdhw2                                       = 32, // f8.8    Domestic hot water temperature 2 (°C)
    Texhaust                                    = 33, // s16     Boiler exhaust temperature(°C)
    TboilerHeatExchanger                        = 34, // f8.8    Boiler heat exchanger temperature(°C)
    BoilerFanSpeedSetpointAndActual             = 35, // u8/u8     Boiler fan speed Setpoint and actual value
    FlameCurrent                                = 36, // f8.8    Electrical current through burner flame[μA]
    TrCH2                                       = 37, // f8.8    Room temperature for 2nd CH circuit(°C)
    RelativeHumidity                            = 38, // f8.8    Actual relative humidity as a percentage
    TrOverride2                                 = 39, // f8.8    Remote Override Room Setpoint 2
    TdhwSetUBTdhwSetLB                          = 48, // s8/s8     DHW Setpoint upper & lower bounds for adjustment(°C)
    MaxTSetUBMaxTSetLB                          = 49, // s8/s8     Max CH water Setpoint upper & lower bounds for adjustment(°C)
    TdhwSet                                     = 56, // f8.8    DHW Setpoint(°C) (Remote parameter 1)
    MaxTSet                                     = 57, // f8.8    Max CH water Setpoint(°C) (Remote parameters 2)
    StatusVentilationHeatRecovery               = 70, // flag8/flag8   Master and Slave Status flags ventilation / heat - recovery
    Vset                                        = 71, // -/u8  Relative ventilation position (0-100%). 0% is the minimum set ventilation and 100% is the maximum set ventilation.
    ASFflagsOEMfaultCodeVentilationHeatRecovery = 72, // flag8/u8  Application-specific fault flags and OEM fault code ventilation / heat-recovery
    OEMDiagnosticCodeVentilationHeatRecovery    = 73, // u16     An OEM-specific diagnostic/service code for ventilation / heat-recovery system
    SConfigSMemberIDCodeVentilationHeatRecovery = 74, // flag8/u8  Slave Configuration Flags / Slave MemberID Code ventilation / heat-recovery
    OpenThermVersionVentilationHeatRecovery     = 75, // f8.8    The implemented version of the OpenTherm Protocol Specification in the ventilation / heat-recovery system.
    VentilationHeatRecoveryVersion              = 76, // u8/u8     Ventilation / heat-recovery product version number and type
    RelVentLevel                                = 77, // -/u8  Relative ventilation (0-100%)
    RHexhaust                                   = 78, // -/u8  Relative humidity exhaust air (0-100%)
    CO2exhaust                                  = 79, // u16     CO2 level exhaust air (0-2000 ppm)
    Tsi                                         = 80, // f8.8    Supply inlet temperature (°C)
    Tso                                         = 81, // f8.8    Supply outlet temperature (°C)
    Tei                                         = 82, // f8.8    Exhaust inlet temperature (°C)
    Teo                                         = 83, // f8.8    Exhaust outlet temperature (°C)
    RPMexhaust                                  = 84, // u16     Exhaust fan speed in rpm
    RPMsupply                                   = 85, // u16     Supply fan speed in rpm
    RBPflagsVentilationHeatRecovery             = 86, // flag8/flag8   Remote ventilation / heat-recovery parameter transfer-enable & read/write flags
    NominalVentilationValue                     = 87, // u8/-  Nominal relative value for ventilation (0-100 %)
    TSPventilationHeatRecovery                  = 88, // u8/u8     Number of Transparent-Slave-Parameters supported by TSP’s ventilation / heat-recovery
    TSPindexTSPvalueVentilationHeatRecovery     = 89, // u8/u8     Index number / Value of referred-to transparent TSP’s ventilation / heat-recovery parameter.
    FHBsizeVentilationHeatRecovery              = 90, // u8/u8     Size of Fault-History-Buffer supported by ventilation / heat-recovery
    FHBindexFHBvalueVentilationHeatRecovery     = 91, // u8/u8     Index number / Value of referred-to fault-history buffer entry ventilation / heat-recovery
    Brand                                       = 93, // u8/u8     Index number of the character in the text string ASCII character referenced by the above index number
    BrandVersion                                = 94, // u8/u8     Index number of the character in the text string ASCII character referenced by the above index number
    BrandSerialNumber                           = 95, // u8/u8     Index number of the character in the text string ASCII character referenced by the above index number
    CoolingOperationHours                       = 96, // u16     Number of hours that the slave is in Cooling Mode. Reset by zero is optional for slave
    PowerCycles                                 = 97, // u16     Number of Power Cycles of a slave (wake-up after Reset), Reset by zero is optional for slave
    RFsensorStatusInformation                   = 98, // special/special   For a specific RF sensor the RF strength and battery level is written
    RemoteOverrideOperatingModeHeatingDHW       = 99, // special/special   Operating Mode HC1, HC2/ Operating Mode DHW
    RemoteOverrideFunction                     = 100, // flag8/-   Function of manual and program changes in master and remote room Setpoint
    StatusSolarStorage                         = 101, // flag8/flag8   Master and Slave Status flags Solar Storage
    ASFflagsOEMfaultCodeSolarStorage           = 102, // flag8/u8  Application-specific fault flags and OEM fault code Solar Storage
    SConfigSMemberIDcodeSolarStorage           = 103, // flag8/u8  Slave Configuration Flags / Slave MemberID Code Solar Storage
    SolarStorageVersion                        = 104, // u8/u8     Solar Storage product version number and type
    TSPSolarStorage                            = 105, // u8/u8     Number of Transparent - Slave - Parameters supported by TSP’s Solar Storage
    TSPindexTSPvalueSolarStorage               = 106, // u8/u8     Index number / Value of referred - to transparent TSP’s Solar Storage parameter.
    FHBsizeSolarStorage                        = 107, // u8/u8     Size of Fault - History - Buffer supported by Solar Storage
    FHBindexFHBvalueSolarStorage               = 108, // u8/u8     Index number / Value of referred - to fault - history buffer entry Solar Storage
    ElectricityProducerStarts                  = 109, // U16     Number of start of the electricity producer.
    ElectricityProducerHours                   = 110, // U16     Number of hours the electricity produces is in operation
    ElectricityProduction                      = 111, // U16     Current electricity production in Watt.
    CumulativElectricityProduction             = 112, // U16     Cumulative electricity production in KWh.
    UnsuccessfulBurnerStarts                   = 113, // u16     Number of un - successful burner starts
    FlameSignalTooLowNumber                    = 114, // u16     Number of times flame signal was too low
    OEMDiagnosticCode                          = 115, // u16     OEM - specific diagnostic / service code
    SuccessfulBurnerStarts                     = 116, // u16     Number of succesful starts burner
    CHPumpStarts                               = 117, // u16     Number of starts CH pump
    DHWPumpValveStarts                         = 118, // u16     Number of starts DHW pump / valve
    DHWBurnerStarts                            = 119, // u16     Number of starts burner during DHW mode
    BurnerOperationHours                       = 120, // u16     Number of hours that burner is in operation(i.e.flame on)
    CHPumpOperationHours                       = 121, // u16     Number of hours that CH pump has been running
    DHWPumpValveOperationHours                 = 122, // u16     Number of hours that DHW pump has been running or DHW valve has been opened
    DHWBurnerOperationHours                    = 123, // u16     Number of hours that burner is in operation during DHW mode
    OpenThermVersionMaster                     = 124, // f8.8    The implemented version of the OpenTherm Protocol Specification in the master.
    OpenThermVersionSlave                      = 125, // f8.8    The implemented version of the OpenTherm Protocol Specification in the slave.
    MasterVersion                              = 126, // u8/u8     Master product version number and type
    SlaveVersion                               = 127, // u8/u8     Slave product version number and type
};

// Independent of the Arduino transport so host tests exercise the firmware codec.
struct OpenThermFrame {
    using Type = OpenThermMessageType;
    using ID = OpenThermMessageID;

    static constexpr bool parity(uint32_t frame) {
        return std::popcount(frame) % 2 != 0;
    }

    static constexpr Type getMessageType(uint32_t frame) {
        return static_cast<Type>((frame >> 28) & 7);
    }

    static constexpr ID getDataID(uint32_t frame) {
        return static_cast<ID>((frame >> 16) & 0xff);
    }

    static constexpr uint32_t buildRequest(Type type, ID id, uint16_t data = 0) {
        uint32_t frame = (uint32_t(type) << 28) | (uint32_t(id) << 16) | data;
        return frame | (uint32_t(parity(frame)) << 31);
    }

    static constexpr uint32_t buildResponse(Type type, ID id, uint16_t data) {
        return buildRequest(type, id, data);
    }

    static constexpr bool isValidRequest(uint32_t frame) {
        return !parity(frame) && getMessageType(frame) <= Type::INVALID_DATA;
    }

    static constexpr bool isValidResponse(uint32_t frame) {
        return !parity(frame) && getMessageType(frame) >= Type::READ_ACK;
    }

    // OT/+ 4.4. A negative reply is a complete conversation, but carries no sample.
    static constexpr bool matches(uint32_t request, uint32_t response) {
        if (!isValidRequest(request) || !isValidResponse(response) || getDataID(request) != getDataID(response))
            return false;
        switch (getMessageType(response)) {
            case Type::READ_ACK:  return getMessageType(request) == Type::READ_DATA;
            case Type::WRITE_ACK: return getMessageType(request) == Type::WRITE_DATA;
            default:              return true;
        }
    }

    static constexpr uint32_t buildSetBoilerStatusRequest(bool ch, bool dhw = false, bool cooling = false,
            bool otc = false, bool ch2 = false, bool summer = false, bool blockDhw = false, uint16_t overlay = 0) {
        const uint16_t flags = ch | (dhw << 1) | (cooling << 2) | (otc << 3)
                             | (ch2 << 4) | (summer << 5) | (blockDhw << 6);
        return buildRequest(Type::READ_DATA, ID::Status, (flags << 8) | overlay);
    }

    static constexpr double getFloat(uint32_t frame) {
        return static_cast<int16_t>(frame & 0xffff) / 256.0;
    }

    static constexpr uint16_t fixed88(double value) {
        if (value != value)
            return 0;
        if (value >= 32767.0 / 256)
            return 0x7fff;
        if (value <= -128)
            return 0x8000;
        return static_cast<uint16_t>(static_cast<int16_t>(value * 256));
    }

    static constexpr uint16_t temperatureToData(double value) {
        return fixed88(value < 0 ? 0 : value > 100 ? 100 : value);
    }
};
