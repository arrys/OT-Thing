#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace MqttCommands {
// HA can serialize whole percentages as e.g. 42.0. Reject partial
// conversions, out-of-range values and broker replays.
constexpr std::optional<uint8_t> coolingPercent(std::string_view payload, bool retained) {
    if (retained || payload.empty())
        return std::nullopt;
    unsigned value = 0;
    size_t i = 0;
    while (i < payload.size() && payload[i] >= '0' && payload[i] <= '9') {
        value = value * 10 + (payload[i++] - '0');
        if (value > 100)
            return std::nullopt;
    }
    if (i == 0)
        return std::nullopt;
    if (i < payload.size()) {
        if (payload[i++] != '.' || i == payload.size())
            return std::nullopt;
        for (; i < payload.size(); ++i)
            if (payload[i] != '0')
                return std::nullopt;
    }
    return static_cast<uint8_t>(value);
}

// A retained replay must not override a locally managed switch on reconnect.
constexpr std::optional<bool> liveSwitch(std::string_view payload, bool retained) {
    if (!retained && payload == "ON")
        return true;
    if (!retained && payload == "OFF")
        return false;
    return std::nullopt;
}
}
