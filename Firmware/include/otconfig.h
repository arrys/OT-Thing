#pragma once

#include <algorithm>
#include <ArduinoJson.h>
#include "otprotocol.h"

namespace OTProtocol {
// 2.59 and the settings page both use 10 degrees when this field is absent.
inline double chOffTemperature(JsonObjectConst boiler) {
    return std::clamp(boiler["chOffTemp"] | 10.0, 0.0, 40.0);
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
