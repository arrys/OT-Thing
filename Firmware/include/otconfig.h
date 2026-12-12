#pragma once

#include <algorithm>
#include <ArduinoJson.h>
#include "otprotocol.h"
#include "mqttcommands.h"

namespace OTProtocol {
// 2.59 and the settings page both use 10 degrees when this field is absent.
inline double chOffTemperature(JsonObjectConst boiler) {
    return std::clamp(boiler["chOffTemp"] | 10.0, 0.0, 40.0);
}

// Read legacy settings (including 2.59's 70 C maximum) within the same
// limits as live commands. Reject new out-of-range uploads before saving.
inline bool normalizeDhw(JsonObject boiler) {
    constexpr auto range = MqttCommands::hotWater;
    auto normalize = [range](JsonVariant value) {
        if (value.is<double>() && range.contains(value.as<double>()))
            return true;
        const double temp = value | 45.0;
        value.set(std::isfinite(temp) ? std::clamp(temp, range.low, range.high) : 45.0);
        return false;
    };
    bool valid = true;
    if (!boiler["dhwTemperature"].isUnbound())
        valid = normalize(boiler["dhwTemperature"]);
    JsonArray slots = boiler["dhwSchedule"]["entries"].as<JsonArray>();
    for (JsonObject entry : slots)
        if (!normalize(entry["temp"]))
            valid = false;
    return valid;
}

// Only 2.59 Master and Repeater configurations can omit the bypass flag.
// A missing or malformed setting must never opt into driving either port.
inline PortConfig readPortConfig(JsonObjectConst config) {
    const auto mode = config["otMode"];
    const auto bypass = config["bypass"];
    const auto slave = config["enableSlave"];
    // JSON.parse also treats 1, 1.0 and 1e0 as the same number. Compare
    // before converting so fractional and out-of-range roles fail closed.
    if (!mode.is<double>())
        return {};
    const double value = mode.as<double>();
    if (value != 1 && value != 2 && value != 3)
        return {};
    const int role = static_cast<int>(value);
    if (bypass.isUnbound()) {
        if (role != OTMODE_MASTER && role != OTMODE_REPEATER)
            return {};
        if (role == OTMODE_MASTER && !slave.isUnbound() && !slave.is<bool>())
            return {};
    } else if (!bypass.is<bool>()) {
        return {};
    }
    return portConfig(role, !bypass.isUnbound(), bypass | false, slave | false);
}
}
