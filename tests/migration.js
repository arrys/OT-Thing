const assert = require("node:assert/strict");
const html = require("node:fs").readFileSync("Firmware/data/index.html", "utf8");
const source = html.match(/function migrateConfig\(settings\) \{[\s\S]*?\n            \}/)[0];
const migrate = require("node:vm").runInNewContext("(" + source + ")");
for (const [settings, mode, bypass] of require("./portconfig.json")) {
    const original = JSON.stringify(settings);
    for (let pass = 0; pass < 2; ++pass) {
        migrate(settings);
        assert.equal(settings.otMode, mode, original);
        assert.equal(settings.bypass, bypass, original);
        assert.equal(Object.hasOwn(settings, "enableSlave"), false);
    }
}
