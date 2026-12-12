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
                      "room": "heat", "water": "heat",
                      "room_attempts": "0.0", "water_attempts": "0.0",
                      "room_command": "idle", "water_command": "idle"}
        self.targets = {"room": 16, "water": 53}
        self.report = {"slave": {"connected": True}, "heatercircuit": [{"roomsetpoint": 16}],
                       "dhw": {"setpoint": 53}}
        self.last_run = 0
        self.command_time = 0
        self.request_time = 0
        self.options = ["idle", "away", "home", "approach", "approach_away", "manual", "failed"]
        self.km = 3
        self.source = "gps"
        self.changed = 0

    def context(self, trigger):
        def states(entity):
            return self.state[entity]

        # HA supports both states(id) and states[id].
        class States:
            __call__ = staticmethod(states)

            def __getitem__(_, entity):
                changed = self.last_run if entity.endswith("_attempts") else self.changed
                if entity.endswith("_command"):
                    changed = self.command_time
                if entity.endswith("_request"):
                    changed = self.request_time
                return SimpleNamespace(last_changed=changed)

        ctx = dict(trigger=trigger, tracker="gps", resident="resident",
                   approaches=templates["approaches"], room="room", water="water", room_request="room_request",
                   water_request="water_request", requests=templates["requests"],
                   room_command="room_command", water_command="water_command",
                   states=States(), state_attr=lambda e, attr: self.source if attr == 'source' else
                   self.options if attr == "options" else self.targets[e],
                   is_state=lambda e, val: self.state[e] == val,
                   has_value=lambda e: self.state[e] not in ("unknown", "unavailable"),
                   distance=lambda zone, p: self.km if p == "resident" else p["distance"], now=lambda: 100,
                   as_timestamp=lambda value, default=None: value if value is not None else default)
        for key in ("intent", "manual_targets", "adjustment_command"):
            ctx[key] = render(templates[key], ctx)
        return ctx

    def decide(self, entity="room", trigger=None, apply=False, queued_command=None):
        ctx = self.context(trigger or dict(id="report", payload_json=self.report))
        if queued_command:
            ctx["adjustment_command"] = queued_command
        if not render(config["conditions"][0]["value_template"], ctx):
            return "keep"
        inputs = dict(room_home=20, room_away=16, water_home=53, water_away=40)
        template = next(row for row in config["actions"][0]["repeat"]["for_each"]
                        if row["entity"] == entity)
        item = {key: inputs.get(value, value) for key, value in template.items()}
        ctx["repeat"] = dict(item=item)
        for key, template in sequence[0]["variables"].items():
            ctx[key] = render(template, ctx)
        for branch in sequence[1]["choose"]:
            if not render(branch["conditions"], ctx):
                continue
            for action in branch["sequence"]:
                if "if" in action:
                    if not render(action["if"], ctx):
                        continue
                    action = action["then"][0]
                target = render(action["target"]["entity_id"], ctx)
                if action["action"] == "input_number.set_value":
                    value = action["data"]["value"]
                    if apply:
                        self.state[target] = str(render(value, ctx) if isinstance(value, str) else value)
                elif action["action"] == "climate.set_temperature":
                    self.assertEqual(entity, target)
                    return render(action["data"]["temperature"], ctx)
                elif action["action"] == "input_select.select_option":
                    option = render(action["data"]["option"], ctx)
                    if apply:
                        self.state[target] = option
                    if target == item["helper"]:
                        return option
                    self.assertEqual(target, item["command"])
                else:
                    self.fail(action["action"])
            break  # HA choose executes only the first matching branch.
        return "keep"

    def test_manual_preset_during_pending_command(self):
        for attempts in ("0", "1.0", "3"):
            self.state.update(room_attempts=attempts, room_request="home")
            event = dict(id="adjustment", entity_id="room",
                         from_state=dict(state="heat", attributes=dict(temperature=20)),
                         to_state=dict(state="heat", attributes=dict(temperature=16)))
            self.assertEqual(self.decide(trigger=event, apply=True), "manual")
            self.assertEqual(self.decide(), "keep")
            self.assertEqual(self.state["water_request"], "idle")

    def test_turning_away_while_disconnected(self):
        for km in (4.5, 14):
            self.state.update(room_request="approach", resident="work", water_request="away")
            self.report["slave"]["connected"] = False
            event = dict(id="presence", from_state=person("work", 4), to_state=person("work", km))
            self.assertEqual(self.decide(trigger=event, apply=True), "idle")
            self.assertEqual(self.decide("water", event), "keep")
            self.report["slave"]["connected"] = True
            self.assertEqual(self.decide(), "keep")

    def test_recheck_approach_at_reconnect(self):
        self.state.update(room_request="approach", resident="not_home")
        self.assertEqual(self.decide(), "approach_away")
        for self.km, self.source, self.request_time in (
                (14, "gps", 0), (None, "gps", 0), (3, "other", 0), (3, "gps", -800)):
            self.assertEqual(self.decide(), "idle")

    def test_bound_and_reset_attempts(self):
        for i in range(3):
            self.assertEqual(self.decide(apply=True), 20)
            self.assertEqual(self.state["room_attempts"], str(i + 1))
            self.assertEqual(self.state["water_attempts"], "0.0")
        self.last_run = 90
        self.assertEqual(self.decide(), "keep")
        self.last_run = 80
        self.report["heatercircuit"][0]["roomsetpoint"] = 20
        self.assertEqual(self.decide(), "keep")  # Confirmation precedes the climate update.
        self.targets["room"] = 20
        self.assertEqual(self.decide(), "idle")  # Both now agree.
        self.report["heatercircuit"][0]["roomsetpoint"] = 16
        self.assertEqual(self.decide(apply=True), "failed")
        self.assertEqual(self.decide(), "keep")
        event = dict(id="presence", from_state=person("work", 5), to_state=person("work", 4))
        self.assertEqual(self.decide(trigger=event), "keep")
        event = dict(id="presence", from_state=person("home"), to_state=person("work"))
        self.assertEqual(self.decide(trigger=event, apply=True), "away")
        self.assertEqual(self.state["room_attempts"], "0")

    def test_attempts_not_spent_offline_or_reset_by_repeated_approach(self):
        self.state.update(room_request="approach", resident="work", room_attempts="2")
        self.report["slave"]["connected"] = False
        self.assertEqual(self.decide(apply=True), "keep")
        event = dict(id="presence", from_state=person("work", 5), to_state=person("work", 4))
        self.assertEqual(self.decide(trigger=event, apply=True), "keep")
        self.assertEqual(self.state["room_attempts"], "2")
        self.report["slave"]["connected"] = True
        self.state["room_attempts"] = "unavailable"
        self.assertEqual(self.decide(), "keep")

    def test_crossing_radius_does_not_restart_away_retries(self):
        self.state.update(water_request="away", resident="work")
        def move(a, b):
            self.km = b
            return self.decide("water", dict(id="presence", from_state=person("work", a),
                                             to_state=person("work", b)), True)

        for count in range(1, 4):
            self.assertEqual(self.decide("water", apply=True), 40)
            self.last_run = 95
            self.assertEqual(move(5.1, 4.9), "approach_away")
            # An unchanged 53 while approaching is not proof the 40 was received.
            self.assertEqual(self.decide("water", apply=True), "keep")
            self.assertEqual(self.state["water_command"], "away")
            self.assertEqual(move(4.9, 5.1), "away")
            self.assertEqual(self.decide("water", apply=True), "keep")
            self.assertEqual(self.state["water_attempts"], str(count))
            self.last_run = 80
        self.assertEqual(self.decide("water", apply=True), "failed")
        self.assertEqual(move(5.1, 4.9), "keep")
        self.assertEqual(move(4.9, 5.1), "keep")
        arrival = dict(id="presence", from_state=person("work", 1), to_state=person("home"))
        self.assertEqual(self.decide("water", arrival, True), "home")
        self.assertEqual(self.state["water_attempts"], "0")

    def test_failed_preheat_cannot_rearm_itself(self):
        self.state.update(room_request="approach_away", resident="work")
        for count in range(1, 4):
            self.assertEqual(self.decide(apply=True), 20)
            self.assertEqual(self.state["room_attempts"], str(count))
        self.assertEqual(self.decide(apply=True), "failed")
        self.assertEqual(self.state["room_command"], "idle")
        self.assertEqual(self.decide(), "keep")

    def test_manual_hold_even_if_command_helper_is_unavailable(self):
        self.state["room_command"] = "unavailable"
        self.assertEqual(self.decide("room", self.adjustment("room", 20, 19), True), "manual")
        self.assertEqual(self.state["room_command"], "unavailable")

    def test_goal_reversal_is_not_confirmation(self):
        self.state.update(water_request="away", resident="work")
        self.assertEqual(self.decide("water", apply=True), 40)
        approach = dict(id="presence", from_state=person("work", 6), to_state=person("work", 3))
        self.assertEqual(self.decide("water", approach, True), "approach_away")
        self.assertEqual(self.decide("water", apply=True), "keep")
        self.assertEqual(self.state["water_attempts"], "1")
        self.assertEqual(self.state["water_command"], "away")
        self.assertEqual(self.decide("water", self.adjustment("water", 53, 40), True), "keep")

    def test_withdraw_preserves_interrupted_departure(self):
        self.state.update(room_request="idle", water_request="manual", resident="work")
        self.targets["room"] = self.report["heatercircuit"][0]["roomsetpoint"] = 20
        self.report["slave"]["connected"] = False
        for before, after, decision in [
                (person("home"), person("work", 6), "away"),
                (person("work", 6), person("work", 4), "approach_away"),
                (person("work", 4), person("work", 3), "keep"),
                (person("work", 3), person("work", 6), "away")]:
            event = dict(id="presence", from_state=before, to_state=after)
            self.assertEqual(self.decide(trigger=event, apply=True), decision)
            self.assertEqual(self.decide("water", event, True), "keep")
        self.report["slave"]["connected"] = True
        self.assertEqual(self.decide(apply=True), 16)
        self.assertEqual(self.state["water_request"], "manual")

    def test_approach_can_preheat_until_expiry_or_arrival(self):
        self.state.update(water_request="approach_away", resident="work")
        self.targets["water"] = self.report["dhw"]["setpoint"] = 40
        self.assertEqual(self.decide("water", apply=True), 53)
        self.targets["water"] = self.report["dhw"]["setpoint"] = 53
        self.assertEqual(self.decide("water", apply=True), "keep")
        self.request_time = -801
        self.assertEqual(self.decide("water", apply=True), "away")
        self.assertEqual(self.decide("water"), 40)
        self.state.update(water_request="approach_away", resident="home")
        self.assertEqual(self.decide("water"), "idle")
        arrival = dict(id="presence", from_state=person("work", 1), to_state=person("home"))
        self.assertEqual(self.decide("water", arrival), "home")

    def test_turnaround_after_confirmed_departure(self):
        self.state.update(resident="work", room_request="manual")
        def move(before, after):
            return self.decide("water", dict(id="presence", from_state=before, to_state=after), True)

        self.assertEqual(move(person("home"), person("work", 6)), "away")
        self.assertEqual(self.decide("water", apply=True), 40)
        self.targets["water"] = self.report["dhw"]["setpoint"] = 40
        self.assertEqual(self.decide("water", apply=True), "idle")
        self.assertEqual(move(person("work", 6), person("work", 3)), "approach_away")
        self.assertEqual(self.decide("water", apply=True), 53)
        self.targets["water"] = self.report["dhw"]["setpoint"] = 53
        self.assertEqual(self.decide("water", apply=True), "keep")
        self.assertEqual(move(person("work", 3), person("work", 7)), "away")
        self.assertEqual(self.state["water_command"], "idle")
        self.assertEqual(self.decide("water", apply=True), 40)
        self.assertEqual(self.state["room_request"], "manual")

    def test_reconnect_remembers_the_away_preset_before_preheating(self):
        self.state.update(room="unavailable", room_request="idle", resident="work")
        self.targets["room"] = None
        move = dict(id="presence", from_state=person("work", 6), to_state=person("work", 3))
        self.assertEqual(self.decide(trigger=move, apply=True), "approach")
        self.state["room"] = "heat"
        self.targets["room"] = 16
        self.assertEqual(self.decide(apply=True), "approach_away")
        self.assertEqual(self.decide(), 20)

    def test_legacy_helper_does_not_drop_departure(self):
        self.options.remove("approach_away")
        self.state.update(room_request="away", resident="work")
        approach = dict(id="presence", from_state=person("work", 6), to_state=person("work", 4))
        self.assertEqual(self.decide(trigger=approach, apply=True), "keep")
        self.assertEqual(self.state["room_request"], "away")

    def test_tracker(self):
        for invalid in ("unknown", "unavailable"):
            for before, after in [(invalid, "home"), ("home", invalid), (invalid, "not_home")]:
                self.assertEqual(self.context(dict(id="presence", from_state=person(before),
                                                   to_state=person(after)))["intent"], "ignore")
        for before, after, expected in [("home", "work", "away"), ("work", "home", "home"),
                                        ("not_home", "not_home", "approach")]:
            event = dict(id="presence", from_state=person(before, 6), to_state=person(after, 4))
            self.assertEqual(self.context(event)["intent"], expected)

    def adjustment(self, entity, before, after):
        return dict(id="adjustment", entity_id=entity,
                    from_state=dict(state="heat", attributes=dict(temperature=before)),
                    to_state=dict(state="heat", attributes=dict(temperature=after)))

    def test_optimistic_rollback_does_not_cancel_retry(self):
        for entity, before, after in (("room", 16, 20), ("water", 53, 40)):
            self.setUp()
            pending = entity + "_request"
            self.state[pending] = "home" if entity == "room" else "away"
            self.state["resident"] = "home" if entity == "room" else "work"
            self.assertEqual(self.decide(entity, apply=True), after)
            self.last_run = 95
            self.targets[entity] = after
            self.assertEqual(self.decide(entity, self.adjustment(entity, before, after), True), "keep")
            self.targets[entity] = before
            self.assertEqual(self.decide(entity, self.adjustment(entity, after, before), True), "keep")
            self.last_run = 80
            self.assertEqual(self.decide(entity, apply=True), after)
            self.assertEqual(self.state[entity + "_attempts"], "2")

    def test_report_before_climate_update(self):
        self.assertEqual(self.decide(apply=True), 20)
        self.report["heatercircuit"][0]["roomsetpoint"] = 20
        self.assertEqual(self.decide(apply=True), "keep")
        self.targets["room"] = 20
        self.assertEqual(self.decide(trigger=self.adjustment("room", 16, 20), apply=True), "keep")
        self.assertEqual(self.decide(apply=True), "idle")
        self.assertEqual(self.state["room_request"], "idle")

    def test_queued_ack_after_confirmation(self):
        self.state.update(water_request="idle", water_attempts="1")
        ack = self.adjustment("water", 53, 40)
        self.assertEqual(self.decide("water", ack, queued_command="away"), "keep")
        self.assertEqual(self.decide("water", ack), "manual")
        self.assertEqual(self.decide("water", self.adjustment("water", 53, 49),
                                     queued_command="away"), "manual")

    def test_late_command_after_goal_changes(self):
        self.state.update(resident="work", water_request="away")
        self.assertEqual(self.decide("water", apply=True), 40)
        approach = dict(id="presence", from_state=person("work", 6), to_state=person("work", 3))
        self.assertEqual(self.decide("water", approach, True), "approach_away")
        self.assertEqual(self.state["water_command"], "away")
        self.assertEqual(self.decide("water", self.adjustment("water", 53, 40), True), "keep")
        self.assertEqual(self.state["water_request"], "approach_away")
        self.targets["water"] = self.report["dhw"]["setpoint"] = 40
        self.assertEqual(self.decide("water", apply=True), 53)
        self.assertEqual(self.state["water_command"], "home")
        withdraw = dict(id="presence", from_state=person("work", 3), to_state=person("work", 6))
        self.assertEqual(self.decide("water", withdraw, True), "away")
        self.assertEqual(self.decide("water", self.adjustment("water", 40, 53), True), "keep")
        self.assertEqual(self.state["water_request"], "away")
        event = self.adjustment("water", 40, 53)
        event["to_state"]["context"] = dict(user_id="me")
        self.assertEqual(self.decide("water", event, True), "manual")
        self.assertEqual(self.state["water_command"], "idle")

    def test_optimistic_rollback_across_zone_reversal(self):
        for entity, home, away in (("room", 20, 16), ("water", 53, 40)):
            for start, other, wanted, late in (("home", "work", home, away),
                                                ("work", "home", away, home)):
                for mqtt_first in (True, False):
                    self.setUp()
                    self.state.update(room_request="idle", water_request="idle", resident=other)
                    self.state[entity + "_request"] = "home" if other == "home" else "away"
                    data, key = ((self.report["dhw"], "setpoint") if entity == "water"
                                 else (self.report["heatercircuit"][0], "roomsetpoint"))
                    self.targets[entity] = data[key] = wanted
                    self.assertEqual(self.decide(entity, apply=True), late)
                    self.command_time = 96
                    self.targets[entity] = late
                    self.assertEqual(self.decide(entity, self.adjustment(entity, wanted, late), True), "keep")

                    self.state["resident"] = start
                    back = dict(id="presence", from_state=person(other), to_state=person(start))
                    self.decide(entity, back, True)
                    self.assertEqual(self.state[entity + "_attempts"], "0")
                    if mqtt_first:
                        self.assertEqual(self.decide(entity, apply=True), "keep")
                    self.targets[entity] = wanted
                    rollback = self.adjustment(entity, late, wanted)
                    rollback["to_state"]["context"] = dict(user_id="me")
                    self.assertEqual(self.decide(entity, rollback), "manual")
                    self.assertEqual(self.decide(entity, self.adjustment(entity, late, wanted + 1)), "manual")
                    rollback["to_state"]["context"] = dict(user_id=None)
                    self.command_time = 85
                    self.assertEqual(self.decide(entity, rollback), "manual")
                    self.command_time = 96
                    self.assertEqual(self.decide(entity, rollback, True), "keep")
                    if not mqtt_first:
                        self.assertEqual(self.decide(entity, apply=True), "keep")

                    self.targets[entity] = data[key] = late
                    self.assertEqual(self.decide(entity, self.adjustment(entity, wanted, late), True), "keep")
                    self.assertEqual(self.decide(entity, apply=True), wanted)
                    self.assertEqual(self.state[entity + "_attempts"], "1")

    def test_return_before_previous_command_arrives(self):
        for entity, home, away in (("room", 20, 16), ("water", 53, 40)):
            for start, other, wanted, late in (("home", "work", home, away),
                                                ("work", "home", away, home)):
                for mqtt_first in (True, False):
                    self.setUp()
                    self.state.update(room_request="idle", water_request="idle", resident=start)
                    data, key = ((self.report["dhw"], "setpoint") if entity == "water"
                                 else (self.report["heatercircuit"][0], "roomsetpoint"))
                    self.targets[entity] = data[key] = wanted

                    def move(before, after):
                        self.state["resident"] = after
                        event = dict(id="presence", from_state=person(before), to_state=person(after))
                        self.decide(entity, event, apply=True)

                    move(start, other)
                    self.assertEqual(self.decide(entity, apply=True), late)
                    self.last_run = 96
                    move(other, start)
                    self.assertEqual(self.state[entity + "_attempts"], "0")
                    # An unchanged report must not erase the in-flight command.
                    self.assertEqual(self.decide(entity, apply=True), "keep")
                    self.assertNotEqual(self.state[entity + "_command"], "idle")
                    event = self.adjustment(entity, wanted, late)
                    explicit = self.adjustment(entity, wanted, late)
                    explicit["to_state"]["context"] = dict(user_id="me")
                    self.assertEqual(self.decide(entity, explicit), "manual")
                    if mqtt_first:
                        data[key] = late
                        self.assertEqual(self.decide(entity, apply=True), "keep")
                    self.targets[entity] = late
                    self.assertEqual(self.decide(entity, event, apply=True), "keep")
                    if not mqtt_first:
                        self.assertEqual(self.decide(entity, apply=True), "keep")
                    data[key] = late
                    self.assertEqual(self.decide(entity, apply=True), wanted)
                    self.assertEqual(self.state[entity + "_attempts"], "1")
                    self.targets[entity] = data[key] = wanted
                    self.assertEqual(self.decide(entity, apply=True), "idle")

    def test_late_preheat_after_cancellation_and_retry_interval(self):
        for entity, away, home in (("water", 40, 53), ("room", 16, 20)):
            for mqtt_first in (True, False):
                self.setUp()
                self.state.update(resident="work", room_request="idle")
                data, key = ((self.report["dhw"], "setpoint") if entity == "water"
                             else (self.report["heatercircuit"][0], "roomsetpoint"))
                self.targets[entity] = data[key] = away
                approach = dict(id="presence", from_state=person("work", 6), to_state=person("work", 3))
                withdraw = dict(id="presence", from_state=person("work", 3), to_state=person("work", 6))
                self.assertEqual(self.decide(entity, approach, True), "approach_away")
                self.assertEqual(self.decide(entity, apply=True), home)
                self.assertEqual(self.decide(entity, withdraw, True), "away")
                self.last_run = 84
                self.request_time = 85
                self.assertEqual(self.decide(entity, apply=True), "keep")
                self.assertEqual(self.state[entity + "_command"], "home")
                self.assertEqual(self.state[entity + "_attempts"], "1")
                if mqtt_first:
                    data[key] = home
                    self.assertEqual(self.decide(entity, apply=True), "keep")
                self.targets[entity] = home
                self.assertEqual(self.decide(entity, self.adjustment(entity, away, home), True), "keep")
                if not mqtt_first:
                    self.assertEqual(self.decide(entity, apply=True), "keep")
                data[key] = home
                self.assertEqual(self.decide(entity, apply=True), away)
                self.assertEqual(self.state[entity + "_command"], "away")
                self.targets[entity] = data[key] = away
                self.assertEqual(self.decide(entity, apply=True), "idle")
                self.assertEqual(self.state[entity + "_attempts"], "0")

    def test_dashboard_preset_during_cancellation(self):
        for entity, home, away in (("room", 20, 16), ("water", 53, 40)):
            for first in ("mqtt", "entity"):
                for arrival in (True, False):
                    self.setUp()
                    wanted, manual = (home, away) if arrival else (away, home)
                    self.state.update(room_request="idle", water_request="idle",
                                      resident="home" if arrival else "work")
                    self.state[entity + "_request"] = "home" if arrival else "away"
                    self.state[entity + "_command"] = "away" if arrival else "home"
                    self.state[entity + "_attempts"] = "0" if arrival else "1"
                    self.targets[entity] = wanted
                    record, key, src = ((self.report["dhw"], "setpoint", "lastSetpointSrc")
                                        if entity == "water" else
                                        (self.report["heatercircuit"][0], "roomsetpoint", "roomSetpointSrc"))
                    record[key] = wanted
                    record[src] = -2
                    self.assertEqual(self.decide(entity), "keep")  # old, unchanged reading
                    event = self.adjustment(entity, wanted, manual)
                    if first == "entity":
                        self.targets[entity] = manual
                        self.assertEqual(self.decide(entity, event, True), "keep")
                    record[key] = manual
                    self.assertEqual(self.decide(entity, apply=True), "manual")
                    self.targets[entity] = manual
                    self.assertEqual(self.decide(entity, apply=True), "keep")
                    self.assertEqual(self.state[entity + "_request"], "manual")
                    self.assertEqual(self.state[entity + "_command"], "idle")

    def test_flow_source_is_not_room_origin(self):
        self.state.update(room_request="away", room_command="home", room_attempts="0", resident="work")
        self.report["heatercircuit"][0].update(roomsetpoint=20, lastSetpointSrc=-2)
        self.targets["room"] = 20
        self.assertEqual(self.decide(), 16)

    def test_cancelled_preheat_respects_manual_and_expires(self):
        self.state.update(water_request="away", water_command="home", water_attempts="1", resident="work")
        self.targets["water"] = self.report["dhw"]["setpoint"] = 40
        self.assertEqual(self.decide("water", apply=True), "keep")
        change = self.adjustment("water", 40, 53)
        change["to_state"]["context"] = dict(user_id="me")
        self.assertEqual(self.decide("water", change), "manual")
        self.assertEqual(self.decide("water", self.adjustment("water", 40, 49)), "manual")
        self.request_time = -801
        self.assertEqual(self.decide("water", apply=True), "idle")
        self.assertEqual(self.state["water_command"], "idle")
        self.assertEqual(self.decide("water", self.adjustment("water", 40, 53)), "manual")

    def test_cancelled_command_expires_during_outage(self):
        for entity, home, away in (("room", 20, 16), ("water", 53, 40)):
            for arrival in (True, False):
                for first in ("adjustment", "report", "expiry"):
                    self.setUp()
                    wanted, change = (home, away) if arrival else (away, home)
                    self.state.update(room_request="idle", water_request="idle",
                                      resident="home" if arrival else "work")
                    self.state[entity + "_request"] = "home" if arrival else "away"
                    self.state[entity + "_command"] = "away" if arrival else "home"
                    self.state[entity + "_attempts"] = "0" if arrival else "1"
                    self.targets[entity] = wanted
                    self.report["slave"]["connected"] = False
                    self.request_time = -799  # 899 seconds since cancellation
                    event = self.adjustment(entity, wanted, change)
                    timer = dict(id="expiry", entity_id=entity + "_request")
                    self.assertEqual(self.decide(entity, timer), "keep")
                    self.assertEqual(self.decide(entity, event), "keep")
                    self.request_time = -800  # exactly 15 minutes
                    if first == "expiry":
                        self.assertEqual(self.decide(entity, timer, True), "idle")
                        self.assertEqual(self.state[entity + "_command"], "idle")
                    self.request_time = -801
                    self.report["slave"]["connected"] = True
                    if entity == "water":
                        self.report["dhw"]["setpoint"] = change
                    else:
                        self.report["heatercircuit"][0]["roomsetpoint"] = change
                    if first == "report":
                        self.assertEqual(self.decide(entity, apply=True), "manual")
                    self.targets[entity] = change
                    self.assertEqual(self.decide(entity, event, True), "keep" if first == "report" else "manual")
                    self.assertEqual(self.decide(entity, apply=True), "keep")
                    self.assertEqual(self.state[entity + "_request"], "manual")
                    self.assertEqual(self.state[entity + "_command"], "idle")

    def test_expiry_only_ends_reversed_commands(self):
        self.state.update(water_request="away", water_command="home", water_attempts="3",
                          room_request="home", room_command="home", room_attempts="1")
        self.request_time = -800
        timer = dict(id="expiry", entity_id="water_request")
        self.assertEqual(self.decide("room", timer, True), "keep")
        self.assertEqual(self.decide("water", timer, True), "failed")
        self.assertEqual(self.state["room_command"], "home")
        self.assertEqual(self.state["water_command"], "idle")

    def test_late_preheat_success_starts_a_full_away_budget(self):
        for entity, home, away in (("room", 20, 16), ("water", 53, 40)):
            for attempts in ("1", "2", "3"):
                self.setUp()
                self.state.update(room_request="idle", resident="work")
                self.state[entity + "_request"] = "away"
                self.state[entity + "_command"] = "home"
                self.state[entity + "_attempts"] = attempts
                data, key = ((self.report["dhw"], "setpoint") if entity == "water"
                             else (self.report["heatercircuit"][0], "roomsetpoint"))
                self.targets[entity] = data[key] = away
                self.assertEqual(self.decide(entity, apply=True), "keep")
                self.assertEqual(self.state[entity + "_attempts"], attempts)
                self.targets[entity] = data[key] = home
                self.assertEqual(self.decide(entity, apply=True), away)
                self.assertEqual(self.state[entity + "_attempts"], "1")
                self.assertEqual(self.state[entity + "_command"], "away")
                # The counter timestamp can stay unchanged on a 1 -> 1 correction.
                self.command_time = 95
                self.assertEqual(self.decide(entity, apply=True), "keep")
                self.command_time = 85
                self.assertEqual(self.decide(entity, apply=True), away)
                self.assertEqual(self.decide(entity, apply=True), away)
                self.assertEqual(self.state[entity + "_attempts"], "3")
                self.assertEqual(self.decide(entity, apply=True), "failed")
                self.assertEqual(self.decide(entity), "keep")

    def test_missing_command_helper_stops_sends(self):
        self.state["room_command"] = "unavailable"
        self.assertEqual(self.decide(), "keep")

    def test_external_preset_after_confirmed_preheat_is_manual(self):
        for entity, away, home in (("room", 16, 20), ("water", 40, 53)):
            self.setUp()
            self.state.update(resident="work")
            self.state[entity + "_request"] = "approach_away"
            def report(value):
                self.targets[entity] = value
                if entity == "room":
                    self.report["heatercircuit"][0]["roomsetpoint"] = value
                else:
                    self.report["dhw"]["setpoint"] = value

            report(away)
            self.assertEqual(self.decide(entity, apply=True), home)
            self.last_run = 94
            report(home)
            self.decide(entity, apply=True)
            self.assertEqual(self.state[entity + "_attempts"], "0")
            self.assertEqual(self.state[entity + "_request"], "approach_away")
            report(away)
            event = self.adjustment(entity, home, away)  # No HA user ID.
            self.assertEqual(self.decide(entity, event, True), "manual")
            self.last_run = 75
            self.assertEqual(self.decide(entity, apply=True), "keep")

    def test_preheat_confirmation_can_precede_both_climate_events(self):
        self.state.update(resident="work", water_request="approach_away")
        self.targets["water"] = self.report["dhw"]["setpoint"] = 40
        self.assertEqual(self.decide("water", apply=True), 53)
        self.last_run = 95
        self.report["dhw"]["setpoint"] = 53
        self.decide("water", apply=True)
        self.assertEqual(self.state["water_command"], "preheated")
        self.assertEqual(self.decide("water", self.adjustment("water", 40, 53), True), "keep")
        self.assertEqual(self.decide("water", self.adjustment("water", 53, 40), True), "manual")

    def test_mqtt_override_before_climate_update_after_preheat(self):
        for entity, away, home in (("water", 40, 53), ("room", 16, 20)):
            for change in (away, away + 1):
                self.setUp()
                self.state.update(resident="work")
                self.state[entity + "_request"] = "approach_away"
                data, key = ((self.report["dhw"], "setpoint") if entity == "water"
                             else (self.report["heatercircuit"][0], "roomsetpoint"))
                self.targets[entity] = data[key] = away
                self.assertEqual(self.decide(entity, apply=True), home)
                self.last_run = 94
                self.targets[entity] = data[key] = home
                self.decide(entity, apply=True)
                self.assertEqual(self.state[entity + "_command"], "preheated")
                self.assertEqual(self.decide(entity, apply=True), "keep")
                data[key] = change  # raw MQTT arrived, HA still shows home
                self.assertEqual(self.decide(entity, apply=True), "manual")
                self.assertEqual(self.state[entity + "_command"], "idle")
                self.targets[entity] = change
                self.assertEqual(self.decide(entity, self.adjustment(entity, home, change), True), "keep")
                self.last_run = 74
                self.assertEqual(self.decide(entity, apply=True), "keep")
                self.assertEqual(self.state[entity + "_request"], "manual")

    def test_explicit_adjustment_still_wins_during_retry(self):
        self.assertEqual(self.decide(apply=True), 20)
        self.last_run = 95
        self.assertEqual(self.decide(trigger=self.adjustment("room", 20, 19)), "manual")
        event = self.adjustment("room", 20, 16)
        event["to_state"]["context"] = dict(user_id="me")
        self.assertEqual(self.decide(trigger=event), "manual")

    def test_failed_or_optimistic_command(self):
        self.assertEqual(self.decide(), 20)
        self.targets["room"] = 20  # optimistic HA echo, no firmware confirmation
        self.state["room_attempts"] = "1.0"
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
        self.state.update(water_request="away", water_attempts="1.0", water_command="away")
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
