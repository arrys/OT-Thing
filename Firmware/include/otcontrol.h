#pragma once

#include <OpenTherm.h>
#include "otprotocol.h"
#include <map>
#include <mutex>
#include "ArduinoJson.h"
#include "util.h"
#include "masterrequests.h"
#include "CHcontrol.h"
#include "dhwControl.h"
#include "vent.h"
#include "flamestats.h"
#include "otvalues.h"

const uint8_t NUM_HEATCIRCUITS = 2;

struct SlaveRequestStruct {
    OpenThermMessageID idReq;
    OpenThermMessageType typeReq;
    uint16_t dataReq;
    OpenThermMessageType typeResp;
    uint16_t dataResp;
};

class OTControl {
friend class BrandInfo;
friend class SemMaster;
public:
    friend void otCbSlave(unsigned long response, OpenThermResponseStatus status);
    friend void otCbMaster(unsigned long response, OpenThermResponseStatus status);
    friend void IRAM_ATTR handleIrqMaster();
    friend void IRAM_ATTR handleIrqSlave();
    friend void IRAM_ATTR handleTimerIrqMaster();
    friend void IRAM_ATTR handleTimerIrqSlave();
    friend class OTValue;
    std::map<OpenThermMessageID, uint16_t> extraValues;
    std::map<OpenThermMessageID, uint16_t>::iterator extraIterator {extraValues.begin()};
private:
    void OnRxMaster(const unsigned long msg, const OpenThermResponseStatus status);
    void OnRxSlave(const unsigned long msg, const OpenThermResponseStatus status);
    void replyToRead(uint32_t msg);
    void replyToWrite(uint32_t msg);
    void relayRequest(uint32_t msg);
    void masterPinIrq();
    void slavePinIrq();
    void hwYield();
    unsigned long buildBrandResponse(const OpenThermMessageID id, const String &str, const uint8_t idx);
    bool sendChDiscoveries(const uint8_t ch, const bool en);
    bool isMaster() const;
    bool hasSlave() const;
    void sendResponse(const unsigned long msg, const char source = 0);
    OTProtocol::MasterSchedule schedule;
    bool sendStatus();
    bool sendControls();
    bool coolingControlAvailable() const;
    void retryCoolingControl();
    void pollExtra();
    using OTMode = OTProtocol::OTMode;
    using enum OTProtocol::OTMode;
    OTMode otMode;
    void setOTMode(const OTMode mode);
    enum SlaveApplication: uint8_t {
        SLAVEAPP_HEATCOOL = 0,
        SLAVEAPP_VENT = 1,
        SLAVEAPP_SOLAR = 2
    } slaveApp;
    CHcontrol chcontrol[NUM_HEATCIRCUITS];
    void loopRoomComp(const uint8_t ch);
    void loopRetLimit(const uint8_t ch);
    unsigned long nextPiCtrl { 0 };
    struct {
        bool otc;
        double chOffTemp;
        bool ch2AlwaysOn;
        bool useChOffTemp;
        SavedSetting<uint8_t> modulation;
        SavedSetting<bool> summer, blockDhw;
    } boilerConfig;
    struct {
        uint8_t maxModulation;
        bool summerMode;
        bool dhwBlocking;
        OTProtocol::CoolingMode cooling;
        uint8_t coolingCtrl;
    } boilerCtrl;
    FlameStats flameStats;
    bool discFlag {true};
    OTProtocol::Exchange exchange;
    uint16_t id_scan {256};
    using ID = OpenThermMessageID;
    OTWriteRequest setBoilerRequest[NUM_HEATCIRCUITS]{{ID::TSet, 10}, {ID::TsetCH2, 10}};
    OTWriteRequest setRoomTemp[NUM_HEATCIRCUITS]{{ID::Tr, 60}, {ID::TrCH2, 60}};
    OTWriteRequest setRoomSetPoint[NUM_HEATCIRCUITS]{{ID::TrSet, 60}, {ID::TrSetCH2, 60}};
    OTWriteRequest setMasterConfigMember{ID::MConfigMMemberIDcode, 180};
    OTWriteRequest setOutsideTemp{ID::Toutside, 60};
    OTWriteRequest setMaxModulation{ID::MaxRelModLevelSetting, 180};
    OTWriteRequest setProdVersion{ID::MasterVersion, 180};
    OTWriteRequest setOTVersion{ID::OpenThermVersionMaster, 180};
    OTWriteRequest setMaxCh{ID::MaxTSet, 180};
    OTWriteRequest setCoolingCtrlSetpoint{ID::CoolingControl, 10};
    uint8_t masterMemberId;
    struct OTInterface {
        OTInterface(const uint8_t inPin, const uint8_t outPin, const bool isSlave);
        OpenTherm hal;
        uint32_t txCount;
        uint32_t rxCount;
        uint32_t timeoutCount;
        uint32_t invalidCount;
        OTProtocol::Link link;
        unsigned long lastTx; // millis
        SemaphoreHandle_t mutex;
        bool sendRequest(const char source, const unsigned long msg);
        void resetCounters();
        void onReceive(const char source, const unsigned long msg);
        bool sendResponse(char source, unsigned long msg);
        bool isConnected() const;
        void writeJson(JsonObject &obj) const;
    } master, slave;
    bool portsReady {false};
    std::mutex portMutex;
    OTProtocol::Bypass bypass;
    uint16_t statusReqOvl {0}; // will be or'ed to status request as this is needed by some boilers
    std::atomic<bool> init {false};
    bool noDhwSet;
    std::vector<OpenThermMessageID> suppressedMessages;
public:
    DHWControl dhwControl;
    VentControl ventCtrl;
    OTControl();
    void begin();
    void loop();
    bool slaveRequest(SlaveRequestStruct &srs);
    bool sendRequest(const char source, const unsigned long msg);
    void getJson(JsonObject &obj);
    void setConfig(JsonObject &config);
    void setChTemp(const double temp, const uint8_t channel, const Sensor::Source src);
    void setChCtrlMode(const HADiscovery::ClimateMode mode, const uint8_t channel);
    void setDhwCtrlMode(const HADiscovery::ClimateMode mode);
    bool setCoolingMode(const bool on);
    bool setCoolingCtrl(uint8_t percent);
    // Re-read the slave capability words on the next poll cycle.
    //
    // The heat/cool config is also polled every 30 seconds; ventilation config
    // is normally read once. Clear setFlag so a manual request invalidates the
    // displayed report until a fresh reply arrives, and refresh HA discovery.
    //
    // The re-read happens asynchronously in the main loop, so callers should
    // re-read /status rather than expect a fresh value in the same call.
    bool repollCapabilities(JsonObject response);
    // Profiles override effective capabilities without changing appliance reports.
    const OTProtocol::ApplianceProfile &profile() const { return boilerCtrl.cooling.profile; }
    bool sendDiscovery();
    bool sendCapDiscoveries();
    void forceFlowCalc(const uint8_t channel);
    void setOverrideChOn(const bool ovrd, const uint8_t channel);
    void setOverrideChFlow(const bool ovrd, const uint8_t channel);
    void setMaxMod(const int mm);
    void setRoomMode(const HADiscovery::ClimateMode mode, const uint8_t channel);
    double flowMaximum(uint8_t channel) const { return chcontrol[channel].getFlowMax(); }
    void setFlowMin(const double flowMin, const uint8_t channel);
    void setBypass(bool enabled);
    bool activeBypass() const { return init && bypass.enabled(); }
    void setSummerMode(const bool summerMode);
    void setDhwBlocking(const bool dhwBlocking);
    bool getFlame() const;
    bool getOverrideEnabled() const;
    void setTurboShift(const double shift, const uint8_t channel);
    void setTurboDuration(const uint32_t duration, const uint8_t channel);
    bool masterConnected() const;
    bool slaveConnected() const;
    void setOtValue(OTValue *otval, const OpenThermMessageType mt, const uint16_t data);
    bool acceptRoomTarget(uint8_t ch, bool retained) { return chcontrol[ch].acceptTarget(retained); }
    void startScanIds();
};

extern OTControl otcontrol;
