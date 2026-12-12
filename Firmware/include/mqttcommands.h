#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace MqttCommands {
// A partial conversion or a missing sensor reading must never become a
// temperature. In particular, zero has a special meaning for flow commands.
struct TemperatureRange {
    double low, high;

    constexpr bool contains(double value) const {
        return low <= value && value <= high;
    }

    std::optional<double> parse(std::string_view payload) const {
        if (payload.empty() || payload.back() == '.' || payload.front() == '.' ||
            payload.starts_with("-.") || (low >= 0 && payload.front() == '-'))
            return std::nullopt;
        double value;
        const auto end = payload.data() + payload.size();
        const auto result = std::from_chars(payload.data(), end, value, std::chars_format::fixed);
        if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value) ||
            !contains(value))
            return std::nullopt;
        return value;
    }
};

inline constexpr TemperatureRange outside{-30, 45}, room{0, 30}, roomTarget{10, 30},
                                  hotWater{5, 65}, turboShift{1, 15};

inline std::optional<double> flowTemperature(std::string_view payload, double maximum, bool retained) {
    // Preserve the explicit live zero command from 2.59. A broker replay
    // must not take the circuit out of Off.
    const auto value = TemperatureRange{0, maximum}.parse(payload);
    if (!value || (*value < 20 && (*value != 0 || retained)))
        return std::nullopt;
    return value;
}

inline TemperatureRange minimumFlow(double maximum) {
    return {10, maximum < 50 ? maximum : 50};
}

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
