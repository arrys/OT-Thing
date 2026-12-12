#include "otconfig.h"
#include <cassert>
#include <fstream>

int main() {
    std::ifstream input("tests/portconfig.json");
    JsonDocument cases;
    assert(!deserializeJson(cases, input));
    assert(cases.size() > 0);
    for (JsonArrayConst row : cases.as<JsonArrayConst>()) {
        const auto ports = OTProtocol::readPortConfig(row[0].as<JsonObjectConst>());
        assert(ports.mode == row[1].as<int>());
        assert(ports.bypass == row[2].as<bool>());
        assert(!ports.bypass || !ports.roomPower());
    }
}
