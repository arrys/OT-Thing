#pragma once
#include <ArduinoJson.h>
#include "scheduler.h"
#include "savedsetting.h"
#include "masterrequests.h"
#include "sensors.h"

class DHWControl {
private:
    Scheduler schedule;
    SavedSetting<bool> savedOn;
    SavedSetting<double> savedSetpoint;
    bool on;
    bool onRU;
    double setpoint;
    double setpointRU {0};
    double setpointRUReadback {0};
    bool getDhwActive() const;
    enum CtrlSource {
        SOURCE_OTTHING = 0,
        SOURCE_ROOMUNIT = 1,
        SOURCE_AUTO = 2
    } ctrlSource {SOURCE_AUTO};
    Sensor::Source lastSetpointSrc {Sensor::SOURCE_NA};
public:
    OTWriteRequest setDhwRequest{OpenThermMessageID::TdhwSet, 30};
    void loop();
    void setConfig(JsonObject &obj);
    bool getOn() const;
    void setOn(const bool on);
    void setOnRU(const bool on);
    double getTemp();
    void getJson(JsonObject &obj);
    bool setSetpoint(const double temp, const Sensor::Source src);
    void setSetpointRU(const double temp);
    double getSetpointRU() const;
    bool sendDiscoveries(const bool en);
    bool acceptTarget(bool retained) {
        return ctrlSource != SOURCE_ROOMUNIT && schedule.acceptTarget(retained);
    }
};