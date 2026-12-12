#include "scheduler.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>

void Scheduler::setConfig(JsonObject obj) {
    std::vector<SchedulerEntry> next;
    JsonArray slots = obj["entries"].as<JsonArray>();
    for (JsonObject item : slots) {
        SchedulerEntry entry{};
        for (char day : item["days"].as<std::string>())
            if (day >= '0' && day <= '6')
                entry.days |= 1 << (day - '0'); // Sunday is bit 0
        if (!entry.days)
            continue;
        entry.temp = item["temp"] | 20.0;
        const char *time = item["time"] | "";
        if (std::strlen(time) != 5 || time[2] != ':' || std::strspn(time, "0123456789") != 2 ||
                std::strspn(time + 3, "0123456789") != 2 || std::atoi(time) > 23 || std::atoi(time + 3) > 59)
            continue;
        entry.time = std::atoi(time) * 60 + std::atoi(time + 3);
        next.push_back(entry);
    }
    const bool enabled = (obj["enabled"] | false) && !next.empty();
    if (active() != enabled || entries != next) {
        entries.swap(next);
        lastIdx = -1;
        state = enabled ? State::WaitingForClock : State::Disabled;
    }
}

bool Scheduler::getSetpoint(double &temp, const tm &now) {
    if (!active())
        return false;

    // Include last week's occurrence before today's first switch point.
    for (int back = 0; back <= 7; ++back) {
        const int day = (now.tm_wday - back + 7) % 7;
        const int limit = back == 0 ? now.tm_hour * 60 + now.tm_min : 24 * 60;
        int best = -1;
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto &entry = entries[i];
            if ((entry.days & (1 << day)) && entry.time <= limit &&
                    (best < 0 || entry.time > entries[best].time))
                best = static_cast<int>(i);
        }
        if (best < 0)
            continue;

        // Identify the actual occurrence, even if bypass skipped it or
        // the most recent slot started in the previous calendar year.
        using namespace std::chrono;
        const sys_days jan1{year{now.tm_year + 1900}/January/1};
        const auto start = jan1 + days{now.tm_yday - back};
        const int startDay = start.time_since_epoch().count();
        if (best == lastIdx && lastDay == startDay)
            return false;
        lastIdx = best;
        lastDay = startDay;
        if (state.exchange(State::Running) == State::Overridden)
            return false;
        temp = entries[best].temp;
        return true;
    }
    return false;
}
