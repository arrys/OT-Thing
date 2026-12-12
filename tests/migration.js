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

// A dashboard refresh must update the saved value as well as the visible switch.
const checkbox = {};
const config = {bypass: false};
let live = true;
const sync = require("node:vm").runInNewContext("(" +
    html.match(/function updateBypassControl\(root=document\) \{[\s\S]*?\n            \}/)[0] + ")",
    {_: () => checkbox, getStatusValueByPath: () => live, config});
for (const state of [true, false, true]) {
    live = state;
    sync({});
    assert.equal(checkbox.checked, state);
    assert.equal(JSON.parse(JSON.stringify(config)).bypass, state);
}
live = undefined;
sync({});
assert.equal(config.bypass, true);
checkbox.disabled = true;
live = false;
sync({});
assert.equal(config.bypass, true);
assert.match(html, /xhr\.open\("POST", "config\?checkBypass=1"\)/);
