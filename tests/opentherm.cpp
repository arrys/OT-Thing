#include "OpenThermFrame.h"
#include <cassert>
#include <cstdio>

using Frame = OpenThermFrame;
using enum OpenThermMessageID;
using enum OpenThermMessageType;

static void frames() {
    const auto read = Frame::buildRequest(READ_DATA, Tboiler);
    const auto write = Frame::buildRequest(WRITE_DATA, TSet, 0x2000);
    const auto invalid = Frame::buildRequest(INVALID_DATA, TSet);
    assert(read == 0x80190000u);
    assert(invalid == 0x20010000u);
    assert(Frame::matches(read, 0xe0190000u));  // DATA_INVALID
    assert(Frame::matches(read, 0x70190000u));  // UNKNOWN_DATA_ID
    assert(Frame::matches(invalid, Frame::buildResponse(DATA_INVALID, TSet, 0)));
    assert(!Frame::matches(invalid, Frame::buildResponse(WRITE_ACK, TSet, 0)));
    assert(!Frame::isValidRequest(Frame::buildRequest(RESERVED, TSet)));
    const auto ack = Frame::buildResponse(READ_ACK, Tboiler, 0x2280);
    assert(Frame::matches(read, ack));
    assert(!Frame::matches(write, ack));
    assert(!Frame::matches(read, Frame::buildResponse(READ_ACK, Tret, 0)));
    assert(!Frame::matches(read, Frame::buildResponse(WRITE_ACK, Tboiler, 0)));
    assert(Frame::matches(write, Frame::buildResponse(WRITE_ACK, TSet, 0x2000)));
    for (unsigned bit = 0; bit < 32; ++bit)
        assert(!Frame::matches(read, ack ^ (1u << bit)));
}

static void statusParity() {
    for (unsigned flags = 0; flags < 128; ++flags) {
        for (unsigned bit = 0; bit <= 16; ++bit) {
            const uint16_t overlay = bit == 16 ? 0 : 1u << bit;
            const auto frame = Frame::buildSetBoilerStatusRequest(flags & 1, flags & 2,
                flags & 4, flags & 8, flags & 16, flags & 32, flags & 64, overlay);
            assert(std::popcount(frame) % 2 == 0);
            assert(Frame::getDataID(frame) == Status);
            assert(Frame::getMessageType(frame) == READ_DATA);
            assert((frame & 0xffff) == ((flags << 8) | overlay));
        }
    }
}

static void fixedPoint() {
    assert(Frame::fixed88(21.5) == 0x1580);
    assert(Frame::fixed88(-5.25) == 0xfac0);
    assert(Frame::fixed88(4.2) == 0x0433);
    assert(Frame::fixed88(128) == 0x7fff);
    assert(Frame::fixed88(-129) == 0x8000);
    for (unsigned word = 0; word <= 0xffff; ++word)
        assert(Frame::fixed88(Frame::getFloat(word)) == word);
}

int main() {
    frames();
    statusParity();
    fixedPoint();
    puts("OpenTherm tests passed");
}
