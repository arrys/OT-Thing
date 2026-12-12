#include "otconfig.h"
#include "savedsetting.h"
#include <cassert>
#include <fstream>

static void profileSave() {
    SavedSetting<bool> ch, dhw;
    SavedSetting<double> temp, flow;
    bool heat = false, water = false;
    double target = 0, supply = 0;
    auto save = [&](bool chOn, double waterTemp) {
        ch.apply(heat, chOn);
        dhw.apply(water, true);
        temp.apply(target, waterTemp);
        flow.apply(supply, 35);
    };
    save(true, 45);
    assert(heat && water && target == 45 && supply == 35);
    heat = water = false;
    target = 53;
    supply = 37;
    save(true, 45); // profile only
    assert(!heat && !water && target == 53 && supply == 37);
    save(false, 40);
    save(true, 40); // explicit edits win independently
    assert(heat && !water && target == 40 && supply == 37);
}

int main() {
    profileSave();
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
