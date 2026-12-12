const assert = require("node:assert/strict");
const html = require("node:fs").readFileSync("Firmware/data/index.html", "utf8");
assert.match(html, /\bchOffTemp:\s*10,/);
const source = html.match(/function migrateConfig\(settings\) \{[\s\S]*?\n            \}/)[0];
const migrate = require("node:vm").runInNewContext("(" + source + ")");
const cases = require("./portconfig.json");
for (const [settings, mode, bypass] of structuredClone(cases)) {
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
const notice = {};
const {sync, restore} = require("node:vm").runInNewContext(
    html.slice(html.indexOf("let restoreBypass"), html.indexOf("function updateUi(root=document)")) +
    "({sync: updateBypassControl, restore: restoreSettings})", {
        _: selector => selector === "#pendingBypass" ? notice : checkbox,
        getStatusValueByPath: () => live, config, migrateConfig: migrate,
        updateUi: () => sync({})
    });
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

// Import on an active controller, including bypass, loopback and malformed
// 2.59 backups. A subsequent status poll must not undo the staged bypass.
checkbox.disabled = false;
for (const [settings, mode, bypass] of cases) {
    live = false;
    restore(structuredClone(settings));
    sync({});
    assert.equal(config.otMode, mode);
    assert.equal(config.bypass, bypass);
    assert.equal(checkbox.checked, bypass);
    assert.equal(notice.hidden, !bypass);
}
live = undefined;
restore({otMode: 0});
assert.equal(config.bypass, true);
live = true;
sync({});
assert.equal(notice.hidden, true);
live = false;
sync({});
assert.equal(config.bypass, false); // live changes resume after confirmation
live = true;
restore({otMode: 1, bypass: false});
assert.equal(config.bypass, true); // an active bypass always wins

// Existing devices and imported backups use the same bounds as the dashboard.
const boiler = {dhwTemperature: 70, dhwSchedule: {entries: [82, 4, 53, "bad"].map(temp => ({temp}))}};
migrate({boiler});
assert.equal(boiler.dhwTemperature, 65);
assert.deepEqual(boiler.dhwSchedule.entries.map(e => e.temp), [65, 5, 53, 45]);
assert.match(html, /field="boiler.dhwTemperature"[\s\S]*?<input type="range" min="5" max="65"/);
assert.match(html, /id="dhwSchedSetpoint" type="number" min="5" max="65"/);
const requests = [];
const statuscache = {dhw: {}};
const adjust = require("node:vm").runInNewContext(
    html.slice(html.indexOf("const SCHEDULE_PROGRAMS ="), html.indexOf("function getScheduleProgramStore")) +
    html.slice(html.indexOf("function adjustDhwSetTemp("), html.indexOf("function setDhwMode(")) +
    "adjustDhwSetTemp", {
        statuscache, parseNumber: Number,
        fetch: path => { requests.push(path); return Promise.resolve({ok: true}); },
        updateHeroMetrics() {}, flashElement() {}
    });
for (const [current, delta] of [[70, -1], [65, 1], [53, -1], [5, -1], [5, 1]]) {
    statuscache.dhw.setpoint = current;
    adjust(delta);
}
assert.deepEqual(requests, ["/set?dhwSetTemp=65", "/set?dhwSetTemp=52", "/set?dhwSetTemp=6"]);

// Unavailable percentage commands must never reach /set, including stale UI values.
const coolingRequests = [];
const adjustCooling = require("node:vm").runInNewContext(
    html.slice(html.indexOf("function adjustCoolingCtrl("), html.indexOf("function setCoolingMode(")) +
    "adjustCoolingCtrl", {
        statuscache, parseNumber: Number,
        fetch: path => { coolingRequests.push(path); return Promise.resolve({ok: true}); },
        updateHeroMetrics() {}, flashElement() {}
    });
statuscache.cooling = {controlAvailable: false, setpoint: 45};
adjustCooling(1);
assert.deepEqual(coolingRequests, []);
statuscache.cooling = {controlAvailable: true, setpoint: 0};
adjustCooling(1);
assert.deepEqual(coolingRequests, ["/set?coolingCtrl=1"]);
