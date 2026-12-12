#include "masterrequests.h"
#include "otcontrol.h"

bool OTWriteRequest::send(uint16_t data) {
    const auto req = OpenTherm::buildRequest(OpenThermMessageType::WRITE_DATA, id, data);
    if (!otcontrol.sendRequest('T', req))
        return false;
    lastSent = millis();
    forced = false;
    return true;
}

bool OTWriteRequest::sendFloat(double value) {
    return send(OpenTherm::fixed88(constrain(value, -100.0, 100.0)));
}

OTWriteRequest::operator bool() const {
    if (!forced && uint32_t(millis() - lastSent) < intervalMs)
        return false;
    const auto *val = OTValue::getMasterValue(id);
    return !val || val->isEnabled();
}
