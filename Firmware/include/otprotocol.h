#pragma once

#include <OpenThermFrame.h>

namespace OTProtocol {
using Frame = OpenThermFrame;
using Type = OpenThermMessageType;
using ID = OpenThermMessageID;

// At most one conversation may be outstanding on the boiler bus.
class Exchange {
    uint32_t request = 0;
    bool pending = false;
    bool fromRoom = false;
public:
    void start(uint32_t frame, bool relay) {
        request = frame;
        pending = true;
        fromRoom = relay;
    }

    bool accept(uint32_t reply, OpenThermResponseStatus status) {
        const bool valid = pending && status == OpenThermResponseStatus::SUCCESS
                           && Frame::matches(request, reply);
        pending = false;
        return valid;
    }

    bool relay() const { return fromRoom; }
    Type type() const { return Frame::getMessageType(request); }
};

inline Type roomWriteResult(ID id, Type type, uint16_t data) {
    using enum OpenThermMessageID;
    const double value = Frame::getFloat(data);
    bool valid;
    switch (id) {
        case TSet:
        case TsetCH2:
        case CoolingControl:
        case MaxRelModLevelSetting:
            valid = value >= 0 && value <= 100;
            break;
        case Tr:
        case TrCH2:
        case TrSet:
        case TrSetCH2:
            valid = value >= -40 && value <= 127;
            break;
        case MaxTSet:
        case TdhwSet:
        case OpenThermVersionMaster:
            valid = value >= 0 && value <= 127;
            break;
        case MConfigMMemberIDcode:
        case MasterVersion:
            valid = true;
            break;
        default:
            return Type::UNKNOWN_DATA_ID;
    }
    return valid && type == Type::WRITE_DATA ? Type::WRITE_ACK : Type::DATA_INVALID;
}

inline Type readResult(bool supported, bool available) {
    if (!supported)
        return Type::UNKNOWN_DATA_ID;
    return available ? Type::READ_ACK : Type::DATA_INVALID;
}
}
