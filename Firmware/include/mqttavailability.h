#pragma once

namespace MqttAvailability {
inline constexpr char offline[] = "0";

constexpr int status(bool appliance, bool roomUnit) {
    return 1 | (appliance ? 2 : 0) | (roomUnit ? 4 : 0);
}

template<class Client>
void disconnect(Client &client, const char *topic) {
    // DISCONNECT suppresses the will. Queue the retained offline message
    // first, or close the transport and let the broker deliver the will.
    const bool queued = client.connected() && client.publish(topic, 1, true, offline) != 0;
    client.disconnect(!queued);
}
}
