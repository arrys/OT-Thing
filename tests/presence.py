"""Exercise the actual blueprint templates without connecting to a broker or heater."""
from ast import literal_eval
from pathlib import Path
from types import SimpleNamespace
import unittest

from jinja2 import Environment, StrictUndefined
import yaml


class Loader(yaml.SafeLoader):
    pass


Loader.add_constructor("!input", lambda loader, node: node.value)
blueprint = Path(__file__).resolve().parents[1] / "Firmware/HA/otthing_presence.yaml"
config = yaml.load(blueprint.read_text(), Loader=Loader)
templates = config["variables"]
sequence = config["actions"][0]["repeat"]["sequence"]
env = Environment(undefined=StrictUndefined)


def render(template, values):
    # HA trims rendered text before converting numbers, lists and booleans.
    value = env.from_string(template).render(values).strip()
    try:
        return literal_eval(value)
    except (ValueError, SyntaxError):
        return value


def person(state, distance=0):
    return dict(state=state, distance=distance, attributes=dict(source="gps"))


class Presence(unittest.TestCase):
    def setUp(self):
        self.state = {"resident": "home", "room_request": "home", "water_request": "idle",
                      "room": "heat", "water": "heat"}
        self.targets = {"room": 16, "water": 53}
        self.report = {"slave": {"connected": True}, "heatercircuit": [{"roomsetpoint": 16}],
                       "dhw": {"setpoint": 53}}
        self.last_run = 0
        self.changed = 0

    def context(self, trigger):
        def states(entity):
            return self.state[entity]

        # HA supports both states(id) and states[id].
        class States:
            __call__ = staticmethod(states)

            def __getitem__(_, entity):
                return SimpleNamespace(last_changed=self.changed)

        ctx = dict(trigger=trigger, tracker="gps", resident="resident",
                   room="room", water="water", room_request="room_request",
                   water_request="water_request", requests=templates["requests"],
                   states=States(), state_attr=lambda e, attr: self.targets[e],
                   is_state=lambda e, val: self.state[e] == val,
                   has_value=lambda e: self.state[e] not in ("unknown", "unavailable"),
                   distance=lambda zone, p: p["distance"], now=lambda: 100,
                   as_timestamp=lambda value, default=None: value if value is not None else default,
                   this=dict(attributes=dict(last_triggered=self.last_run)))
        for key in ("intent", "manual_targets"):
            ctx[key] = render(templates[key], ctx)
        return ctx

    def decide(self, entity="room", trigger=None):
        ctx = self.context(trigger or dict(id="report", payload_json=self.report))
        if not render(config["conditions"][0]["value_template"], ctx):
            return "keep"
        item = dict(entity=entity, helper=entity + "_request", home=20, away=16)
        if entity == "water":
            item.update(home=53, away=40)
        ctx["repeat"] = dict(item=item)
        for key, template in sequence[0]["variables"].items():
            ctx[key] = render(template, ctx)
        for branch in sequence[1]["choose"]:
            if render(branch["conditions"], ctx):
                action = branch["sequence"][0]
                if action["action"] == "climate.set_temperature":
                    return render(action["data"]["temperature"], ctx)
                return render(action["data"]["option"], ctx)
        return "keep"

    def test_tracker(self):
        for invalid in ("unknown", "unavailable"):
            for before, after in [(invalid, "home"), ("home", invalid), (invalid, "not_home")]:
                self.assertEqual(self.context(dict(id="presence", from_state=person(before),
                                                   to_state=person(after)))["intent"], "ignore")
        for before, after, expected in [("home", "work", "away"), ("work", "home", "home"),
                                        ("not_home", "not_home", "approach")]:
            event = dict(id="presence", from_state=person(before, 6), to_state=person(after, 4))
            self.assertEqual(self.context(event)["intent"], expected)

    def test_failed_or_optimistic_command(self):
        self.assertEqual(self.decide(), 20)
        self.targets["room"] = 20  # optimistic HA echo, no firmware confirmation
        self.last_run = 95
        self.assertEqual(self.decide(), "keep")
        self.last_run = 80
        self.assertEqual(self.decide(), 20)
        self.report["heatercircuit"][0]["roomsetpoint"] = 20
        self.assertEqual(self.decide(), "idle")

    def test_disconnected_or_incomplete(self):
        self.report["slave"]["connected"] = False
        self.assertEqual(self.decide(), "keep")
        self.report["slave"]["connected"] = True
        self.changed = 98
        self.assertEqual(self.decide(), "keep")
        self.changed = 0
        self.state["room"] = "unavailable"
        self.assertEqual(self.decide(), "keep")
        self.state["room"] = "heat"
        self.report["heatercircuit"] = []
        self.assertEqual(self.decide(), "keep")

    def test_custom_temperatures_and_stale_request(self):
        self.targets["room"] = 19
        self.assertEqual(self.decide(), "idle")
        self.targets["room"] = 16
        self.report["heatercircuit"][0]["roomsetpoint"] = 19
        self.assertEqual(self.decide(), "idle")
        self.report["heatercircuit"][0]["roomsetpoint"] = 16
        self.state["resident"] = "work"
        self.assertEqual(self.decide(), "idle")
        self.state["resident"] = "unavailable"
        self.assertEqual(self.decide(), "keep")

    def test_unsolicited_preset_but_not_startup_or_own_echo(self):
        event = dict(id="adjustment", entity_id="water",
                     from_state=dict(state="heat", attributes=dict(temperature=53)),
                     to_state=dict(state="heat", attributes=dict(temperature=40)))
        self.assertEqual(self.decide("water", event), "manual")
        self.assertEqual(self.decide("room", event), "keep")
        self.state["water_request"] = "away"
        self.assertEqual(self.decide("water", event), "keep")
        self.state["water_request"] = "idle"
        event["from_state"]["state"] = "unavailable"
        self.assertEqual(self.decide("water", event), "keep")

    def test_presence_during_outage_and_newer_intent(self):
        self.state.update(room="unavailable", room_request="idle")
        event = dict(id="presence", from_state=person("home"), to_state=person("work"))
        self.assertEqual(self.decide(trigger=event), "away")
        self.state["room_request"] = "away"
        event = dict(id="presence", from_state=person("work"), to_state=person("home"))
        self.assertEqual(self.decide(trigger=event), "home")
        self.state.update(room_request="approach", water_request="manual")
        event = dict(id="presence", from_state=person("work", 5), to_state=person("work", 4))
        self.assertEqual(self.decide(trigger=event), "keep")

    def test_manual_preset_and_independent_retry(self):
        event = dict(id="command", event=dict(context=dict(user_id="user"),
                    data=dict(service_data=dict(entity_id=["room"], temperature=16))))
        self.assertEqual(self.decide(trigger=event), "manual")
        self.assertEqual(self.decide("water", event), "keep")
        event["event"]["context"]["user_id"] = None
        self.assertEqual(self.decide(trigger=event), "keep")
        self.state.update(room_request="manual", water_request="away", resident="work")
        self.assertEqual(self.decide(), "keep")
        self.assertEqual(self.decide("water"), 40)
        self.report["dhw"]["setpoint"] = 40
        self.assertEqual(self.decide("water"), "idle")
        event = dict(id="presence", from_state=person("work"), to_state=person("home"))
        self.assertEqual(self.decide(trigger=event), "keep")
        self.assertEqual(self.decide("water", event), "home")


if __name__ == "__main__":
    unittest.main()
