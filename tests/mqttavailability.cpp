#include "mqttavailability.h"
#include "mqttcommands.h"
#include <cassert>
#include <string_view>

struct Client {
    bool online;
    bool queueFull;
    bool published = false;
    bool closed = false;
    bool forced = false;

    bool connected() const { return online; }
    int publish(std::string_view topic, int qos, bool retained, std::string_view payload) {
        assert(online && !closed && !published);
        assert(topic == "otthing/test/status" && qos == 1 && retained && payload == "0");
        published = true;
        return queueFull ? 0 : 42;
    }
    void disconnect(bool force) {
        assert(!closed);
        closed = true;
        forced = force;
    }
};

int main() {
    using MqttCommands::liveSwitch;
    static_assert(liveSwitch("ON", false) == true && liveSwitch("OFF", false) == false);
    static_assert(!liveSwitch("ON", true) && !liveSwitch("OFF", true));
    static_assert(!liveSwitch(std::string_view("OFF\0extra", 9), false));
    for (const char *payload : {"", "on", "off", "OFF ", " ON", "OFF\n", "0", "1", "false", "invalid"})
        assert(!liveSwitch(payload, false).has_value());

    using MqttCommands::coolingPercent;
    static_assert(coolingPercent("0", false) == 0);
    static_assert(coolingPercent("100", false) == 100);
    static_assert(coolingPercent("78.00", false) == 78);
    static_assert(!coolingPercent("78", true) && !coolingPercent("0", true));
    static_assert(!coolingPercent(std::string_view("78\0xx", 5), false));
    for (const char *payload : {"", ".0", "0.", "1.5", "130xyz", "78%", " 1", "1 ", "1e2",
                                 "+4", "-1", "101", "nan", "7.0x", "99999999999999999999"})
        assert(!coolingPercent(payload, false).has_value());

    using MqttAvailability::status;
    static_assert(status(false, false) == 1 && status(true, false) == 3);
    static_assert(status(false, true) == 5 && status(true, true) == 7);

    Client normal{true, false};
    MqttAvailability::disconnect(normal, "otthing/test/status");
    assert(normal.published && normal.closed && !normal.forced);

    Client congested{true, true};
    MqttAvailability::disconnect(congested, "otthing/test/status");
    assert(congested.published && congested.closed && congested.forced);

    Client connecting{false, false};
    MqttAvailability::disconnect(connecting, "otthing/test/status");
    assert(!connecting.published && connecting.closed && connecting.forced);
}
