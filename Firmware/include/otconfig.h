#pragma once

#include <ArduinoJson.h>
#include "otprotocol.h"

namespace OTProtocol {
// Only 2.59 Master and Repeater configurations can omit the bypass flag.
// A missing or malformed setting must never opt into driving either port.
inline PortConfig readPortConfig(JsonObjectConst config) {
    const auto mode = config["otMode"];
    const auto bypass = config["bypass"];
    const auto slave = config["enableSlave"];
    if (!mode.is<int>())
        return {};
    const int role = mode.as<int>();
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
