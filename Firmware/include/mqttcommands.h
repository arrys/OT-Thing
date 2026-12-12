#pragma once

#include <optional>
#include <string_view>

namespace MqttCommands {
// A replay must not override the relay state chosen at startup or on reconnect.
constexpr std::optional<bool> bypass(std::string_view payload, bool retained) {
    if (!retained && payload == "ON")
        return true;
    if (!retained && payload == "OFF")
        return false;
    return std::nullopt;
}
}
