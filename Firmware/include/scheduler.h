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
    enum class State { Disabled, WaitingForClock, Overridden, Running };
    std::atomic<State> state {State::Disabled};
    bool active() const { return state != State::Disabled; }
public:
    void setConfig(JsonObject obj);
    // Called by HTTP/MQTT. A live target entered before the first
    // clock reading wins over the slot already in progress.
    bool acceptTarget(bool retained) {
        if (retained)
            return !active();
        auto waiting = State::WaitingForClock;
        state.compare_exchange_strong(waiting, State::Overridden);
        return true;
    }
    bool getSetpoint(double &temp, const tm &now);
#ifdef ARDUINO
    bool getSetpoint(double &temp) {
        tm now;
        return active() && getLocalTime(&now, 0) && getSetpoint(temp, now);
    }
#endif
};