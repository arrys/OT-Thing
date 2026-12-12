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

static void temperatures() {
    using namespace MqttCommands;
    for (std::string_view payload : {"", "unknown", "unavailable", "53xyz", "26 C", " 21", "21 ",
                                     "1e1", "+21", "21.", ".5", "nan", "-inf", "0x0", "-0", "0junk",
                                     "1.2.3", "99999999999999999999999999999999999999999999"}) {
        assert(!hotWater.parse(payload));
        assert(!roomTarget.parse(payload));
        assert(!flowTemperature(payload, 60, false));
    }
    assert(!hotWater.parse(std::string_view("53\0abc", 6)));
    assert(hotWater.parse("5") == 5 && hotWater.parse("53.0") == 53 && hotWater.parse("65") == 65);
    assert(!hotWater.parse("0") && !hotWater.parse("4.9") && !hotWater.parse("65.1") && !hotWater.parse("82"));
    assert(flowTemperature("0.0", 40, false) == 0 && !flowTemperature("0", 40, true));
    assert(flowTemperature("36.6", 40, true) == 36.6 && flowTemperature("40", 40, false) == 40);
    assert(!flowTemperature("19.9", 40, false) && !flowTemperature("41", 40, false));
    assert(minimumFlow(40).parse("10") == 10 && !minimumFlow(40).parse("41"));
    assert(!minimumFlow(60).parse("51"));
    assert(outside.parse("-12.5") == -12.5 && !outside.parse("-31") && !outside.parse("46"));
    assert(room.parse("0") == 0 && !room.parse("-1") && !room.parse("31"));
    assert(roomTarget.parse("19.5") == 19.5 && !roomTarget.parse("9") && !roomTarget.parse("31"));
    assert(turboShift.parse("5") == 5 && !turboShift.parse("16"));
}

int main() {
    temperatures();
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
