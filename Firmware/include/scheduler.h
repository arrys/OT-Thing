#pragma once

#include <vector>
#include <atomic>
#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <ArduinoJson.h>
#include <stdint.h>
#include <ctime>

class Scheduler {
private:
    struct SchedulerEntry{
        uint8_t days;
        uint16_t time; // minutes after midnight
        double temp;
        bool operator==(const SchedulerEntry &) const = default;
    };
    std::vector<SchedulerEntry> entries;
    int lastIdx {-1};
    int lastDay {-1};
    std::atomic<bool> active {false}; // queried by the MQTT callback
public:
    void setConfig(JsonObject obj);
    // A replay can be an old schedule publication or a manual override.
    // Leave the live target intact until the next actual switch point.
    bool acceptsRetained() const { return !active; }
    bool getSetpoint(double &temp, const tm &now);
#ifdef ARDUINO
    bool getSetpoint(double &temp) {
        tm now;
        return active && getLocalTime(&now, 0) && getSetpoint(temp, now);
    }
#endif
};