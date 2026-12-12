#pragma once

#include <OpenThermFrame.h>

class OTWriteRequest {
    const OpenThermMessageID id;
    const uint32_t intervalMs;
    uint32_t lastSent = 0;
    bool forced = true;
public:
    constexpr OTWriteRequest(OpenThermMessageID id, uint16_t seconds)
        : id(id), intervalMs(seconds * 1000u) {}

    bool send(uint16_t data);
    bool sendFloat(double value);
    void force() { forced = true; }
    explicit operator bool() const;
};
