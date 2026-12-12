#pragma once

#include <stdint.h>

// micros() wraps every 71.6 minutes. Measure only an active wait, then
// disarm it so a long-idle interface cannot become busy again.
class OpenThermDelay {
    uint32_t started = 0;
    uint32_t duration = 0;
public:
    bool ready(uint32_t now) {
        if (now - started < duration)
            return false;
        duration = 0;
        return true;
    }

    void extend(uint32_t now, uint16_t milliseconds) {
        const uint32_t elapsed = now - started;
        const uint32_t wait = milliseconds * 1000u;
        if (elapsed >= duration || wait > duration - elapsed) {
            started = now;
            duration = wait;
        }
    }
};
