#pragma once

#include <optional>
#include <string_view>

namespace MqttCommands {
// A retained replay must not override a locally managed switch on reconnect.
constexpr std::optional<bool> liveSwitch(std::string_view payload, bool retained) {
    if (!retained && payload == "ON")
        return true;
    if (!retained && payload == "OFF")
        return false;
    return std::nullopt;
}
}
