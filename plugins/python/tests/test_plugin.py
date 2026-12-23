"""Tests for ragtime_plugin: the plugin's end against FakeRagtime, and the
real stdio wire in a child process."""

import json
import os
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PACKAGE_ROOT = os.path.dirname(HERE)
sys.path.insert(0, PACKAGE_ROOT)
sys.path.insert(0, os.path.join(PACKAGE_ROOT, "examples", "hello"))

from ragtime_plugin import (  # noqa: E402
    Canvas,
    FakeRagtime,
    Plugin,
    advance,
    globus,
    hand_channel,
    linear,
    menu_item,
    pair,
    pump,
    start_session,
    ui,
)
from ragtime_plugin.fake import check_ops, hand_tag  # noqa: E402
import hello  # noqa: E402

APP = 0xF001


def started(plugin=None, **kwargs):
    plugin = plugin or Plugin(app=APP, name="Test", version="1.2.3")
    fake = FakeRagtime(**kwargs)
    fake.attach(plugin)
    fake.pump()
    return fake, plugin


class Hello(unittest.TestCase):
    def test_hello_says_who_it_is(self):
        plugin = Plugin(app=APP, name="Test", version="1.2.3", max_data=100)
        ready = []
        plugin.on_ready(lambda: ready.append(True))
        fake, _ = started(plugin, call="AG7EW", locator="CN85pm")
        self.assertEqual(fake.hello, {"api": 1, "app": APP, "name": "Test", "version": "1.2.3", "max_data": 100})
        self.assertEqual(ready, [True])
        self.assertTrue(plugin.ready)
        self.assertEqual(plugin.call, "AG7EW")
        self.assertEqual(plugin.locator, "CN85pm")
        self.assertEqual(plugin.max_data, {"broadcast": 100, "session": 100})
        self.assertTrue(plugin.transport.host_up)
        self.assertTrue(plugin.transport.broadcast_ready)
        self.assertFalse(plugin.transport.session_up)

    def test_without_max_data_ragtime_gives_its_room(self):
        _, plugin = started()
        self.assertEqual(plugin.max_data, {"broadcast": 229, "session": 4096})
        self.assertEqual(plugin.room("broadcast", notice="hi"), 229 - 3)

    def test_nothing_before_hello_is_answered(self):
        plugin = Plugin(app=APP, name="Test", version="1")
        with self.assertRaises(RuntimeError):
            plugin.send(b"x")

    def test_a_refused_hello_stops_the_plugin(self):
        plugin = Plugin(app=APP, name="Test", version="1")
        stopped = []
        plugin.on_shutdown(lambda: stopped.append(True))
        fake, _ = started(plugin, app=APP + 1)
        self.assertFalse(plugin.running)
        self.assertEqual(plugin.failed.code, -32004)
        self.assertEqual(stopped, [True])
        self.assertEqual(fake.errors, [("hello", -32004)])


class Sending(unittest.TestCase):
    def test_a_send_goes_through_its_states(self):
        fake, plugin = started(auto=False)
        states = []
        out = plugin.send(b"\x01\x02", to="K7ABC", notice="knocks", start=True,
                          on_state=lambda o: states.append(o.state))
        fake.pump()
        self.assertEqual(states, ["accepted", "queued"])
        self.assertEqual(out.why, "channel")
        sent = fake.sent[0]
        self.assertEqual((sent.path, sent.to, sent.data, sent.notice, sent.start),
                         ("broadcast", "K7ABC", b"\x01\x02", "knocks", True))
        fake.transmit()
        fake.pump()
        self.assertEqual(states, ["accepted", "queued", "transmitted"])
        self.assertEqual(out.time, fake.clock.wall())
        self.assertTrue(out.gone)
        self.assertTrue(out.done)

    def test_too_big_is_rejected_with_no_retry(self):
        fake, plugin = started()
        out = plugin.send(b"x" * 227, notice="ab")
        fake.pump()
        self.assertEqual((out.state, out.reason, out.retry), ("rejected", "too_big", "no"))
        out = plugin.send(b"x" * 226, notice="ab")
        fake.pump()
        self.assertEqual(out.state, "transmitted")

    def test_budget_says_when_to_try_again(self):
        fake, plugin = started()
        fake.reject_next("budget", "after", 42.0)
        out = plugin.send(b"x")
        fake.pump()
        self.assertEqual((out.reason, out.retry, out.after_s), ("budget", "after", 42.0))
        self.assertTrue(out.done)

    def test_no_host_waits_for_ready(self):
        fake, plugin = started()
        fake.set_host(False)
        fake.pump()
        self.assertFalse(plugin.transport.host_up)
        out = plugin.send(b"x")
        fake.pump()
        self.assertEqual((out.reason, out.retry), ("host_down", "when_ready"))

    def test_a_held_message_waits_then_goes(self):
        fake, plugin = started()
        fake.hold("away")
        fake.pump()
        self.assertEqual(plugin.transport.broadcast_held, "away")
        self.assertFalse(plugin.transport.ready("broadcast"))
        out = plugin.send(b"x")
        fake.pump()
        self.assertEqual((out.state, out.why, out.held), ("queued", "held", "away"))
        fake.release()
        fake.pump()
        self.assertEqual(out.state, "transmitted")
        self.assertIsNone(out.why)

    def test_a_state_before_the_answer_is_kept_for_it(self):
        plugin = Plugin(app=APP, name="Test", version="1")
        fake = FakeRagtime(auto=False)
        fake.attach(plugin)
        fake.pump()
        out = plugin.send(b"x")
        # Ragtime's answer and a later state, read in one go: the state
        # is applied once the answer has said whose it is.
        fake._step()
        fake.transmit()
        plugin._step(0.0)
        self.assertEqual(out.state, "transmitted")
        # And a state that came first is held until the answer comes.
        out2 = plugin.send(b"y")
        rid = max(plugin._pending)
        plugin._take(json.dumps({"jsonrpc": "2.0", "method": "send.state",
                                 "params": {"id": 99, "state": "transmitted", "time": 5}}))
        plugin._take(json.dumps({"jsonrpc": "2.0", "id": rid, "result": {"id": 99, "state": "accepted"}}))
        self.assertEqual((out2.id, out2.state, out2.time), (99, "transmitted", 5))

    def test_a_malformed_send_is_an_error(self):
        fake, plugin = started()
        out = plugin.send(b"x", path="broadcast")
        out2 = None
        # A path the SDK won't send.
        with self.assertRaises(ValueError):
            out2 = plugin.send(b"x", path="elsewhere")
        fake.pump()
        self.assertIsNone(out2)
        self.assertEqual(out.state, "transmitted")


class Hearing(unittest.TestCase):
    def test_a_message_comes_as_bytes_with_its_sender(self):
        fake, plugin = started(call="AG7EW")
        heard = []
        plugin.on_message(heard.append)
        fake.hear(b"\x00\xff", "K7ABC", to="AG7EW", notice="hi", snr=-7.5, locator="DM43")
        fake.hear(b"\x01", "W1AW", to="K7ABC")
        fake.pump()
        self.assertEqual(len(heard), 2)
        m = heard[0]
        self.assertEqual((m.path, m.sender, m.to, m.for_me, m.data, m.notice, m.snr, m.locator),
                         ("broadcast", "K7ABC", "AG7EW", True, b"\x00\xff", "hi", -7.5, "DM43"))
        self.assertFalse(heard[1].for_me)

    def test_a_notice_opened_comes_with_its_bytes(self):
        fake, plugin = started(call="AG7EW")
        opened = []
        plugin.on_notice_opened(opened.append)
        fake.open_notice(b"\x05\x01", "K7ABC", notice="asks AG7EW for the board", to="AG7EW", time=1234)
        fake.open_notice(b"\x07", "AG7EW", notice="challenges the net", path="session", ours=True)
        fake.pump()
        self.assertEqual(len(opened), 2)
        m = opened[0]
        self.assertEqual((m.path, m.sender, m.to, m.data, m.notice, m.time, m.ours),
                         ("broadcast", "K7ABC", "AG7EW", b"\x05\x01", "asks AG7EW for the board", 1234, False))
        self.assertEqual((opened[1].path, opened[1].sender, opened[1].to, opened[1].ours),
                         ("session", "AG7EW", None, True))
        self.assertEqual(fake.errors, [])

    def test_bad_lines_from_ragtime_are_ignored(self):
        fake, plugin = started()
        heard = []
        plugin.on_message(heard.append)
        plugin._take("not json")
        plugin._take(json.dumps({"jsonrpc": "2.0", "method": "message", "params": {"data": "%%%"}}))
        plugin._take(json.dumps({"jsonrpc": "2.0", "method": "from.later", "params": {}}))
        fake.hear(b"ok", "K7ABC")
        fake.pump()
        self.assertEqual([m.data for m in heard], [b"ok"])
        self.assertTrue(plugin.running)

    def test_a_handler_that_raises_does_not_stop_the_plugin(self):
        fake, plugin = started()
        heard = []

        @plugin.on_message
        def bad(m):
            raise RuntimeError("oops")

        plugin.on_message(heard.append)
        fake.hear(b"x", "K7ABC")
        fake.pump()
        self.assertEqual(len(heard), 1)
        self.assertTrue(plugin.running)


class Menus(unittest.TestCase):
    def test_menu_and_its_picks(self):
        fake, plugin = started()
        picks = []
        plugin.on_menu(lambda item, call, source: picks.append((item, call, source)))
        plugin.set_menu([menu_item("play", "Play", needs="broadcast"),
                         menu_item("more", "More", items=[menu_item("a", "A", check=True)])])
        plugin.set_menu_for("K7ABC", [menu_item("rematch", "Rematch")])
        fake.pump()
        self.assertEqual(fake.menu[0], {"id": "play", "label": "Play", "needs": "broadcast"})
        self.assertEqual(fake.menu[1]["items"], [{"id": "a", "label": "A", "check": True}])
        self.assertEqual(fake.menu_for["K7ABC"][0]["id"], "rematch")
        plugin.set_menu_for("K7ABC", [])
        fake.invoke_menu("play", "K7ABC", "recent")
        fake.pump()
        self.assertEqual(fake.menu_for, {})
        self.assertEqual(picks, [("play", "K7ABC", "recent")])
        self.assertEqual(fake.errors, [])

    def test_a_bad_menu_is_refused(self):
        fake, plugin = started()
        errors = []
        plugin.request("menu.set", {"items": [{"id": "x" * 33, "label": "X"}]}, on_error=errors.append)
        fake.pump()
        self.assertEqual(errors[0].code, -32602)

    def test_window_note_call_and_active(self):
        fake, plugin = started(call="AG7EW")
        raised = []
        plugin.on_window_raise(lambda: raised.append(True))
        fake.raise_window()
        plugin.note("K7ABC played the centre", call="K7ABC")
        plugin.operator_active()
        answers = []
        plugin.request_call("K7ABC", "for a game", lambda asked, reason: answers.append((asked, reason)))
        plugin.request_call("AG7EW", "myself", lambda asked, reason: answers.append((asked, reason)))
        fake.pump()
        self.assertEqual(raised, [True])
        self.assertEqual(fake.notes, [("broadcast", "K7ABC played the centre", "K7ABC")])
        self.assertEqual(fake.active, 1)
        self.assertEqual(fake.call_requests, [("K7ABC", "for a game")])
        self.assertEqual(answers, [(True, None), (False, "bad_call")])

    def test_a_card_with_a_picture_and_buttons(self):
        fake, plugin = started(call="AG7EW")
        self.assertTrue(plugin.has_cards)
        clicks = []
        plugin.on_card_clicked(lambda tab, id, button: clicks.append((tab, id, button)))
        pic = plugin.card_canvas(120, 40)
        pic.brush("@highlight")
        pic.rect(0, 0, 120, 40)
        pic.text(60, 20, "3-2", "c")
        plugin.card("K7ABC played", id="game-1", call="K7ABC", picture=pic,
                    buttons=[("open", "Open"), ("resign", "Resign")])
        fake.pump()
        self.assertEqual(fake.errors, [])
        card = fake.card("game-1")
        self.assertEqual(card["text"], "K7ABC played")
        self.assertEqual(card["picture"]["width"], 120)
        self.assertEqual(len(card["picture"]["ops"]), 3)
        self.assertEqual(card["buttons"], [{"id": "open", "label": "Open"}, {"id": "resign", "label": "Resign"}])
        # Sent again under its id, it replaces the card where it stands.
        plugin.card("K7ABC won", id="game-1", buttons=[("open", "Open")])
        fake.pump()
        self.assertEqual(len(fake.cards), 1)
        self.assertEqual(fake.card("game-1")["text"], "K7ABC won")
        fake.click_card("game-1", "open")
        fake.click_card("game-1")
        fake.pump()
        self.assertEqual(clicks, [("broadcast", "game-1", "open"), ("broadcast", "game-1", "")])

    def test_bad_cards_are_refused(self):
        fake, plugin = started()
        errors = []
        big = plugin.card_canvas(481, 10)
        plugin.request("chat.card", {"tab": "broadcast", "text": "x", "buttons": [{"id": "a", "label": "A"}]},
                       on_error=errors.append)
        plugin.request("chat.card", {"tab": "broadcast", "text": ""}, on_error=errors.append)
        plugin.request("chat.card", {"tab": "broadcast", "text": "x",
                                     "picture": {"width": big.width, "height": 10, "ops": []}},
                       on_error=errors.append)
        plugin.request("chat.card", {"tab": "files", "text": "x"}, on_error=errors.append)
        plugin.request("chat.card", {"tab": "broadcast", "text": "x", "id": "c",
                                     "buttons": [{"id": "b%d" % i, "label": "B"} for i in range(5)]},
                       on_error=errors.append)
        fake.pump()
        self.assertEqual([e.code for e in errors], [-32602] * 5)
        self.assertEqual(fake.cards, [])

    def test_station_and_limits_changes(self):
        fake, plugin = started()
        seen = []
        plugin.on_station(lambda call, loc: seen.append((call, loc)))
        plugin.on_limits(lambda m: seen.append(m))
        fake.set_station(call="W1AW", locator="FN31")
        fake.set_room(broadcast=225)
        fake.pump()
        self.assertEqual(plugin.call, "W1AW")
        self.assertEqual(seen, [("W1AW", "FN31"), {"broadcast": 225, "session": 4096}])


class ReportLocator(unittest.TestCase):
    """Where reports come from, and unrestricted airtime (docs/PLUGINS.md)."""

    def test_a_locator_for_this_run(self):
        fake, plugin = started()
        self.assertFalse(plugin.locator_override)
        self.assertEqual(plugin.report_locator, "")
        results = []
        plugin.set_report_locator("JO22ab", lambda ok, why: results.append((ok, why)))
        fake.pump()
        self.assertEqual(results, [(False, "not_allowed")])
        self.assertEqual(fake.report_locator, "")

        fake.set_locator_override(True)
        fake.pump()
        self.assertTrue(plugin.locator_override)
        heard = []
        plugin.on_station(lambda call, locator: heard.append((call, locator, plugin.report_locator)))
        plugin.set_report_locator("jo22AB", lambda ok, why: results.append((ok, why)))
        fake.pump()
        self.assertEqual(results[-1], (True, None))
        self.assertEqual(fake.report_locator, "JO22ab")
        self.assertEqual(plugin.report_locator, "JO22ab")
        self.assertEqual(plugin.locator, "CN85pm")      # the operator's own, as Settings has it
        self.assertEqual(heard[-1], ("AG7EW", "CN85pm", "JO22ab"))

        for bad in ("JO", "JO22a", "ZZ22ab", " JO22"):
            plugin.set_report_locator(bad, lambda ok, why: results.append((ok, why)))
            fake.pump()
            self.assertEqual(results[-1], (False, "bad_locator"))
        self.assertEqual(fake.report_locator, "JO22ab")

        plugin.set_report_locator(None, lambda ok, why: results.append((ok, why)))
        fake.pump()
        self.assertEqual(results[-1], (True, None))
        self.assertEqual(plugin.report_locator, "")

        # Unticked, what it set goes.
        plugin.set_report_locator("FN31", None)
        fake.pump()
        self.assertEqual(plugin.report_locator, "FN31")
        fake.set_locator_override(False)
        fake.pump()
        self.assertFalse(plugin.locator_override)
        self.assertEqual(plugin.report_locator, "")
        self.assertEqual(fake.errors, [])

    def test_reading_the_station(self):
        desk = {"rig": {"dial_hz": 7110000, "band": "40 m"}, "gear": {"auto": True, "mode": "cpm-4"}}
        fake, plugin = started(desk=desk)
        self.assertFalse(plugin.desk_read)
        got, refused = [], []
        plugin.get_state(["rig"], got.append, refused.append)
        fake.pump()
        self.assertEqual(got, [])
        self.assertEqual([e.code for e in refused], [-32005])

        fake.set_desk_read(True)
        fake.pump()
        self.assertTrue(plugin.desk_read)
        plugin.get_state(["rig", "gear"], got.append, refused.append)
        fake.pump()
        self.assertEqual(got[-1], desk)
        plugin.get_state(None, got.append, refused.append)
        fake.pump()
        self.assertEqual(sorted(got[-1]), ["gear", "link", "ragchew", "rig", "station", "stations"])
        self.assertEqual(got[-1]["stations"], [])

        fake.set_desk_read(False)
        fake.pump()
        self.assertFalse(plugin.desk_read)
        self.assertEqual(fake.errors, [("state.get", -32005)])

    def test_unrestricted_airtime(self):
        fake, plugin = started()
        self.assertFalse(plugin.transport.unrestricted)
        fake.set_unrestricted(True)
        fake.pump()
        self.assertTrue(plugin.transport.unrestricted)
        self.assertIsNone(plugin.transport.override_remaining_s)   # no end

    def test_budget_clocks_and_throttle(self):
        fake, plugin = started(auto=False)
        t = plugin.transport
        self.assertEqual((t.limit_s, t.used_s, t.next_refill_s, t.full_refill_s, t.override_remaining_s),
                         (60.0, 0.0, 0.0, 0.0, 0.0))
        fake.set_budget(seconds_left=48.0, used_s=12.0, next_refill_s=530.5, full_refill_s=590.0,
                        override_remaining_s=7.5)
        fake.pump()
        t = plugin.transport
        self.assertEqual((t.seconds_left, t.used_s, t.next_refill_s, t.full_refill_s, t.override_remaining_s),
                         (48.0, 12.0, 530.5, 590.0, 7.5))
        with self.assertRaises(TypeError):
            fake.set_budget(nonsense=1)
        # The gap between unasked bursts, told apart from the budget.
        fake.wait_next("throttle", 29.0)
        out = plugin.send(b"\x01")
        fake.pump()
        self.assertEqual((out.state, out.why, out.after_s), ("queued", "throttle", 29.0))

    def test_tidy_locator(self):
        self.assertEqual(globus.tidy_locator("cn85PM"), "CN85pm")
        self.assertEqual(globus.tidy_locator("CN85"), "CN85")
        self.assertEqual(globus.tidy_locator("CN"), "")
        self.assertEqual(globus.tidy_locator("CN85p"), "")


class Globus(unittest.TestCase):
    def test_painted_layers_and_their_frames(self):
        fake, plugin = started()
        self.assertTrue(plugin.has_globus_paint)
        frames = []

        @plugin.on_globus_paint
        def paint(sky):
            frames.append(sky)
            # A dot over 45 N 122 W, 1.2 radii out, when it is in sight.
            x, y, z = sky.project(sky.vector(45.0, -122.0), alt=1.2)
            if sky.shows(x, y, z):
                sky.brush("#ffffff")
                sky.circle(x, y, 2)

        plugin.globus_painted_layer("snow", "Snow", fps=25, above=True)
        fake.pump()
        self.assertEqual(fake.errors, [])
        self.assertEqual(fake.globus_layers["snow"]["paint"], {"fps": 25, "above": True})
        # Looking straight down on 45 N 122 W, north up: it is in the middle.
        out = globus.vector(45.0, -122.0)
        up = globus.vector(45.0 + 90.0, -122.0)
        right = tuple(up[(i + 1) % 3] * out[(i + 2) % 3] - up[(i + 2) % 3] * out[(i + 1) % 3] for i in range(3))
        ops = fake.globus_paint("snow", width=300, height=200, radius=100, right=right, up=up, out=out,
                                pointer=(10, 20), sun=(-23.0, 5.0), ms=777)
        self.assertEqual(ops[-1], ["ellipse", 148, 98, 4, 4])
        sky = frames[-1]
        self.assertEqual((sky.layer, sky.cx, sky.cy, sky.radius), ("snow", 150.0, 100.0, 100.0))
        self.assertEqual((sky.pointer, sky.sun, sky.ms, sky.held), ((10.0, 20.0), (-23.0, 5.0), 777, False))
        w = sky.to_view(globus.vector(45.0, -122.0))
        self.assertAlmostEqual(w[2], 1.0)
        back = sky.to_earth(w)
        for a, b in zip(back, out):
            self.assertAlmostEqual(a, b)
        lat, lon = globus.latlon(out)
        self.assertAlmostEqual(lat, 45.0)
        self.assertAlmostEqual(lon, -122.0)
        # Behind the globe it is hidden, unless it is out past the rim.
        self.assertFalse(sky.shows(150, 100, -0.5))
        self.assertTrue(sky.shows(150 + 110, 100, -0.5))

        # A painted layer has no marks, and fps is 1 to 30.
        errors = []
        plugin.request("globus.layer", {"layer": "x", "title": "X", "paint": {"fps": 60}}, on_error=errors.append)
        plugin.request("globus.layer", {"layer": "x", "title": "X", "paint": {},
                                        "marks": [globus.point("FN31")]}, on_error=errors.append)
        fake.pump()
        self.assertEqual(len(errors), 2)
        self.assertIn("fps", errors[0].message)
        self.assertIn("no marks", errors[1].message)

    def test_layers_drawn_checked_and_removed(self):
        fake, plugin = started()
        self.assertTrue(plugin.has_globus)
        plugin.globus_layer("games", "Games", [
            globus.point("FN31pr", label="W1AW", id="w1aw", tip="W1AW wants chess"),
            globus.path("CN85pm", (51.5, -0.1), dash=True),
            globus.ring(globus.place(45.5, -122.6), 1000, fill="@highlight"),
            globus.square("CN85"),
            globus.area(["CN85", "DN06", "CN95"], colour="#c8281e"),
            globus.line([(0, 0), (0, 10)], width=3),
        ])
        fake.pump()
        self.assertEqual(fake.errors, [])
        marks = fake.globus_layers["games"]["marks"]
        self.assertEqual(marks[0], {"kind": "point", "at": {"locator": "FN31pr"}, "label": "W1AW", "id": "w1aw",
                                    "tip": "W1AW wants chess"})
        self.assertEqual(marks[1]["to"], {"lat": 51.5, "lon": -0.1})
        self.assertEqual(globus.places_in(marks), 1 + 2 + 1 + 1 + 3 + 2)

        # Wrong marks are refused, saying which; the layer stays.
        errors = []
        plugin.request("globus.layer", {"layer": "games", "title": "Games",
                                        "marks": [globus.point("FN31"), globus.ring("CN85", 0)]}, on_error=errors.append)
        plugin.request("globus.layer", {"layer": "x y", "title": "X", "marks": []}, on_error=errors.append)
        plugin.request("globus.layer", {"layer": "p", "title": "P", "marks": [globus.point("FN31", fill="#fff")]},
                       on_error=errors.append)
        fake.pump()
        self.assertEqual(len(fake.globus_layers["games"]["marks"]), 6)
        self.assertEqual([c for m, c in fake.errors], [-32602, -32602, -32602])
        self.assertTrue(errors[0].message.startswith("mark 1: km"))
        self.assertIn("layer must be", errors[1].message)
        self.assertIn("only an area", errors[2].message)

        # Four layers, 500 marks.
        for name in ("b", "c", "d"):
            plugin.globus_layer(name, name, [globus.point((i % 80, 0)) for i in range(100)])
        plugin.globus_layer("e", "E", [])
        fake.pump()
        self.assertEqual(list(fake.globus_layers), ["games", "b", "c", "d"])
        plugin.globus_layer("d", "D", [globus.point((0, 0))] * 300)
        fake.pump()
        self.assertEqual(len(fake.globus_layers["d"]["marks"]), 100)
        plugin.globus_remove("d")
        plugin.globus_layer("e", "E", [])
        fake.pump()
        self.assertEqual(list(fake.globus_layers), ["games", "b", "c", "e"])

    def test_clicks_anywhere_and_on_marks(self):
        fake, plugin = started()
        clicks = []
        plugin.on_globus_click(clicks.append)
        plugin.globus_layer("games", "Games", [globus.point("FN31pr", id="w1aw")])
        fake.pump()
        # Not listening: nothing.
        self.assertFalse(fake.globus_click(41.7, -72.7))
        plugin.globus_listen()
        fake.pump()
        self.assertTrue(fake.globus_click(41.714, -72.727, mark=("games", "w1aw"), station="W1AW", shift=True))
        self.assertTrue(fake.globus_click(-33.9, 151.2))
        fake.pump()
        self.assertEqual(len(clicks), 2)
        c = clicks[0]
        self.assertEqual((c.lat, c.lon, c.locator, c.mark, c.station, c.shift, c.ctrl), (41.71, -72.73, "FN31pr",
                                                                                         ("games", "w1aw"), "W1AW",
                                                                                         True, False))
        self.assertEqual((clicks[1].locator, clicks[1].mark, clicks[1].station), ("QF56oc", None, None))
        # A layer with clicks listens too.
        plugin.globus_listen(False)
        plugin.globus_layer("b", "B", [], clicks=True)
        fake.pump()
        self.assertTrue(fake.globus_click(0, 0))

    def test_hover(self):
        fake, plugin = started()
        hovers = []
        plugin.on_globus_hover(hovers.append)
        plugin.globus_listen(on=False, hover=True)
        fake.pump()
        self.assertTrue(fake.globus_hover(45.51, -122.68))
        self.assertFalse(fake.globus_hover(45.52, -122.67))     # the same square
        self.assertTrue(fake.globus_hover(45.6, -122.68))
        self.assertTrue(fake.globus_hover_off())
        self.assertFalse(fake.globus_hover_off())
        fake.pump()
        self.assertEqual([h.locator for h in hovers[:2]], ["CN85pm", "CN85po"])
        self.assertTrue(hovers[2].off and hovers[2].lat is None)
        self.assertFalse(fake.globus_click(0, 0))

    def test_the_globes_menu(self):
        fake, plugin = started()
        picks, plain = [], []
        plugin.set_globus_menu([menu_item("here", "Game here"), menu_item("dm", "Challenge", needs="station")])
        plugin.on_menu(lambda item, call, source: plain.append((item, call, source)))
        fake.pump()
        self.assertEqual(fake.globus_menu_items[1]["needs"], "station")
        # Without on_globus_menu, on_menu hears it.
        fake.globus_menu("here", 45.5, -122.6)
        fake.pump()
        self.assertEqual(plain, [("here", "", "globus")])
        plugin.on_globus_menu(lambda item, where: picks.append((item, where)))
        fake.globus_menu("dm", 41.7, -72.7, station="W1AW")
        fake.pump()
        self.assertEqual(picks[0][0], "dm")
        self.assertEqual((picks[0][1].locator, picks[0][1].station), ("FN31pq", "W1AW"))
        # "station" is the globe's alone.
        errors = []
        plugin.request("menu.set", {"items": [menu_item("x", "X", needs="station")]}, on_error=errors.append)
        fake.pump()
        self.assertEqual(errors[0].code, -32602)

    def test_locators_match_ragtime(self):
        # The same squares Ragtime's globus::locatorOf gives.
        self.assertEqual(globus.locator_of(45.5123, -122.6789), "CN85pm")
        self.assertEqual(globus.locator_of(41.7, -72.7), "FN31pq")
        self.assertEqual(globus.locator_of(-33.9, 151.2), "QF56oc")
        self.assertEqual(globus.locator_of(0.0, 0.0), "JJ00aa")
        self.assertEqual(globus.locator_of(90.0, 180.0), "AR09ax")
        self.assertEqual(globus.locator_of(-90.0, -180.0), "AA00aa")


class Sessions(unittest.TestCase):
    def test_session_events_and_delivery(self):
        fake, plugin = started(auto=False)
        events = []
        plugin.on_session(lambda state, partner, info: events.append((state, partner, info.get("has_app"))))
        out = plugin.send(b"x", path="session")
        fake.pump()
        self.assertEqual(out.reason, "no_session")
        fake.start_session("K7ABC", has_app=True)
        fake.pump()
        self.assertEqual(events, [("started", "K7ABC", None), ("started", "K7ABC", True)])
        self.assertEqual(plugin.partner, "K7ABC")
        self.assertTrue(plugin.partner_has_app)
        self.assertTrue(plugin.transport.session_up)
        out = plugin.send(b"x", path="session", to="W1AW")
        fake.pump()
        self.assertEqual(out.reason, "bad_to")
        states = []
        out = plugin.send(b"x", path="session", on_state=lambda o: states.append(o.state))
        fake.pump()
        fake.transmit()
        fake.pump()
        self.assertEqual(states, ["accepted", "queued", "transmitted", "delivered"])
        self.assertTrue(out.done)

    def test_a_ragchew_lost_with_a_message_in_flight(self):
        fake, plugin = started(auto=False)
        fake.start_session("K7ABC", has_app=True)
        fake.pump()
        out = plugin.send(b"x", path="session")
        fake.pump()
        # Transmitted, but the far end never acknowledged it.
        s = fake.sent[0]
        s.state = "transmitted"
        fake.notify("send.state", {"id": s.id, "state": "transmitted", "time": 1})
        waiting = plugin.send(b"y", path="session")
        fake.pump()
        fake.end_session("link_lost")
        fake.pump()
        self.assertTrue(out.lost)
        self.assertTrue(out.done)
        self.assertEqual((waiting.state, waiting.reason), ("rejected", "session_ended"))
        self.assertIsNone(plugin.partner)


class Stopping(unittest.TestCase):
    def test_pings_are_answered(self):
        fake, plugin = started()
        rid = fake.ping()
        fake.pump()
        self.assertEqual(fake.answers[rid], {})

    def test_shutdown_is_answered_then_it_stops(self):
        fake, plugin = started()
        stopped = []
        plugin.on_shutdown(lambda: stopped.append(True))
        rid = fake.shutdown()
        self.assertEqual(fake.answers[rid], {})
        self.assertFalse(plugin.running)
        self.assertEqual(stopped, [True])

    def test_stdin_closing_stops_it(self):
        fake, plugin = started()
        fake.close()
        plugin.poll()
        self.assertFalse(plugin.running)

    def test_an_unknown_request_is_refused(self):
        fake, plugin = started()
        rid = fake.request("from.later")
        fake.pump()
        self.assertEqual(fake.answers[rid]["code"], -32601)

    def test_timers_and_call_soon(self):
        fake, plugin = started()
        fired = []
        plugin.after(2.0, fired.append, "two")
        t = plugin.after(1.0, fired.append, "never")
        plugin.after(0.5, fired.append, "half")
        t.cancel()
        plugin.call_soon(fired.append, "soon")
        fake.advance(1.0)
        self.assertEqual(fired, ["soon", "half"])
        fake.advance(1.5)
        self.assertEqual(fired, ["soon", "half", "two"])


class Pairs(unittest.TestCase):
    def test_a_sealed_send_is_sealed_and_mended(self):
        a = FakeRagtime(call="AG7EW", seals=True)
        b = FakeRagtime(call="K7ABC", seals=True)
        pa = Plugin(app=APP, name="Test", version="1")
        pb = Plugin(app=APP, name="Test", version="1")
        heard = []
        pb.on_message(lambda m: heard.append(m))
        a.attach(pa)
        b.attach(pb)
        pair(a, b)
        pump(a, b)
        self.assertTrue(pa.seals)
        states = []
        a.lose_next()
        out = pa.send(b"\x05", sealed=True, on_state=lambda o: states.append(o.state))
        pump(a, b)
        self.assertEqual(states[-1], "transmitted")
        self.assertFalse(out.done)          # its seal is still to come
        self.assertEqual(heard, [])         # lost on the way
        advance(a.SEAL_AFTER_S + 1, a, b)
        self.assertEqual(states[-1], "sealed")
        self.assertTrue(out.done and out.gone)
        self.assertEqual(len(heard), 1)
        self.assertTrue(heard[0].sealed and heard[0].repaired)
        self.assertEqual(heard[0].data, b"\x05")
        self.assertEqual(heard[0].time, out.made)

    def test_sealing_needs_leave(self):
        fake, plugin = started()
        self.assertFalse(plugin.seals)
        out = plugin.send(b"\x01", sealed=True)
        fake.pump()
        self.assertEqual((out.state, out.reason, out.retry), ("rejected", "no_seals", "no"))
        fake.set_seals(True)
        fake.pump()
        self.assertTrue(plugin.seals)
        out = plugin.send(b"\x01", sealed=True)
        fake.pump()
        self.assertEqual(out.state, "transmitted")
        self.assertTrue(fake.sent[-1].sealed)
        # In a ragchew sealed is no matter: the stream is reliable.
        fake.start_session("K7ABC")
        fake.pump()
        out = plugin.send(b"\x02", path="session", sealed=True)
        fake.pump()
        self.assertEqual(out.state, "delivered")
        self.assertFalse(fake.sent[-1].sealed)

    def test_two_stations_say_hello(self):
        a = FakeRagtime(call="AG7EW")
        b = FakeRagtime(call="K7ABC")
        pa, pb = hello.make_plugin(), hello.make_plugin()
        a.attach(pa)
        b.attach(pb)
        pair(a, b)
        pump(a, b)
        self.assertEqual(a.menu, [{"id": "hello", "label": "Say hello"}])
        a.invoke_menu("hello", "K7ABC")
        pump(a, b)
        self.assertEqual(b.notes, [("broadcast", "AG7EW says hello", "AG7EW")])
        self.assertEqual(a.notes, [("broadcast", "K7ABC says hello back", "K7ABC")])
        self.assertEqual([(s.to, s.notice) for s in a.sent], [("K7ABC", "says hello")])
        self.assertEqual([(s.to, s.notice) for s in b.sent], [("AG7EW", "says hello back")])

    def test_in_a_ragchew_it_answers_in_the_ragchew(self):
        a = FakeRagtime(call="AG7EW")
        b = FakeRagtime(call="K7ABC")
        pa, pb = hello.make_plugin(), hello.make_plugin()
        a.attach(pa)
        b.attach(pb)
        pair(a, b)
        start_session(a, b)
        pump(a)
        pa.send(hello.HELLO, path="session")
        pump(a)
        self.assertEqual(b.notes, [("session", "AG7EW says hello", "AG7EW")])
        self.assertEqual(a.notes, [("session", "K7ABC says hello back", "K7ABC")])
        self.assertEqual(b.sent[0].state, "delivered")

    def test_a_shared_clock(self):
        a = FakeRagtime(call="AG7EW")
        b = FakeRagtime(call="K7ABC")
        pa = Plugin(app=APP, name="A", version="1")
        pb = Plugin(app=APP, name="B", version="1")
        a.attach(pa)
        b.attach(pb)
        pair(a, b)
        heard = []
        pb.on_message(heard.append)
        pump(a)
        pa.after(3.0, lambda: pa.send(b"late"))
        advance(2.0, a)
        self.assertEqual(heard, [])
        advance(2.0, a)
        self.assertEqual([m.data for m in heard], [b"late"])
        self.assertEqual(heard[0].time, a.clock.wall_start + 3)


class Hands(unittest.TestCase):
    """Hands: a window after a message, answered by the stations that hear
    it (docs/PLUGINS.md, "Hands")."""

    def two(self, hands=True):
        a = FakeRagtime(call="AG7EW", hands=hands)
        b = FakeRagtime(call="K7ABC", hands=hands)
        pa = Plugin(app=APP, name="Games", version="1")
        pb = Plugin(app=APP, name="Games", version="1")
        a.attach(pa)
        b.attach(pb)
        pair(a, b)
        pump(a, b)
        return a, b, pa, pb

    def test_hello_and_limits_say_hands(self):
        fake, plugin = started(hands=True)
        self.assertTrue(plugin.hands)
        fake.set_hands(False)
        fake.pump()
        self.assertFalse(plugin.hands)
        self.assertEqual(plugin.room("broadcast", hands=True), 229 - 4)

    def test_a_match_by_hand(self):
        # Tyler's case: ask who wants to play, the ones that do raise a Hand.
        a, b, pa, pb = self.two()
        windows = []

        @pb.on_message
        def heard(m):
            windows.append(m.hands)
            if m.data == b"chess?":
                pb.raise_hand(m, 1)

        raised = []
        pb.on_hand_raised(raised.append)
        hands, ends = [], []
        out = pa.send(b"chess?", hands={"delay_s": 4, "channels": 8}, on_hand=hands.append,
                      on_hands_end=ends.append)
        pump(a, b)
        self.assertEqual(out.state, "transmitted")
        self.assertEqual(len(windows), 1)
        w = windows[0]
        self.assertTrue(w.can_raise)
        self.assertEqual((w.delay_s, w.channels, w.raise_within_s), (4.0, 8, 3.0))
        self.assertEqual(a.sent[0].round, w.round)
        self.assertEqual(hands, [])          # nothing goes before the delay
        advance(4.1, a, b)
        self.assertEqual([(h.sender, h.value) for h in hands], [("K7ABC", 1)])
        self.assertIs(hands[0].outgoing, out)
        self.assertEqual(out.round, w.round)
        self.assertEqual(len(raised), 1)
        self.assertEqual((raised[0].state, raised[0].sender, raised[0].round), ("sent", "AG7EW", w.round))
        self.assertEqual(b.raised[0][:3], ("AG7EW", w.round, 1))
        self.assertEqual(ends, [])
        advance(13, a, b)
        self.assertEqual(ends, [out])
        self.assertEqual(out.hands_outcome, "done")
        self.assertEqual(len(out.hands_heard), 1)

    def test_a_poll_by_rounds(self):
        # Jeff's voting case: round after round, those counted stay quiet.
        a = FakeRagtime(call="AG7EW", hands=True)
        poller = Plugin(app=APP, name="Polls", version="1")
        a.attach(poller)
        a.pump()
        votes = {}

        @poller.on_hand
        def vote(hand):
            votes[hand.sender] = hand.value

        first = poller.send(b"poll 1", hands=True)
        a.pump()
        self.assertTrue(a.hand("K7ABC", 2, snr=-12.5))
        self.assertTrue(a.hand("W1AW", 1))
        self.assertFalse(a.hand("W1AW", 1))       # one Hand a station a window
        self.assertTrue(a.hand(None, 3, hash=12345))
        # A second window waits for the first to end.
        second = poller.send(b"poll 1, counted K7ABC W1AW", hands=True)
        a.pump()
        self.assertEqual(second.state, "queued")
        advance(20, a)
        self.assertEqual(first.hands_outcome, "done")
        self.assertEqual(votes, {"K7ABC": 2, "W1AW": 1, None: 3})
        self.assertEqual(first.hands_heard[2].hash, 12345)
        self.assertEqual(first.hands_heard[0].snr, -12.5)
        self.assertEqual(second.state, "transmitted")
        self.assertNotEqual(a.sent[1].round, a.sent[0].round)
        a.end_window("lost")
        a.pump()
        self.assertEqual(second.hands_outcome, "lost")

    def test_raising_rules(self):
        fake, plugin = started(hands=True)
        msgs = []
        plugin.on_message(msgs.append)
        fake.hear(b"x", "K7ABC", hands={"round": 77, "delay_s": 5, "channels": 20})
        fake.pump()
        m = msgs[0]
        self.assertEqual(m.hands.round, 77)
        states = []
        r = plugin.raise_hand(m, 0xFFFFFFFF, on_state=lambda h: states.append(h.state))
        fake.pump()
        self.assertEqual(r.state, "waiting")
        self.assertEqual(r.channel, hand_channel("AG7EW", APP, 77, 20))
        again = plugin.raise_hand("K7ABC", 1, round=77)
        none = plugin.raise_hand("K7ABC", 1, round=78)
        fake.pump()
        self.assertEqual((again.state, again.reason), ("refused", "raised"))
        self.assertEqual(none.reason, "no_window")
        advance(5.1, fake)
        self.assertEqual(states, ["waiting", "sent"])
        # Too late: past the delay less a second.
        fake.hear(b"y", "W1AW", hands={"round": 9, "delay_s": 3, "channels": 8})
        advance(2.5, fake)
        late = plugin.raise_hand(msgs[-1], 1)
        fake.pump()
        self.assertEqual(late.reason, "too_late")
        with self.assertRaises(ValueError):
            plugin.raise_hand(msgs[-1], -1)
        with self.assertRaises(ValueError):
            plugin.raise_hand(Message_without_window(), 1)

    def test_a_hand_dropped(self):
        fake, plugin = started(hands=True)
        msgs = []
        plugin.on_message(msgs.append)
        fake.hear(b"x", "K7ABC", hands={"round": 5, "delay_s": 10, "channels": 40})
        fake.pump()
        gone = []
        plugin.on_hand_raised(gone.append)
        plugin.raise_hand(msgs[0], 3)
        fake.pump()
        self.assertTrue(fake.drop_hand())
        fake.pump()
        self.assertEqual([g.state for g in gone], ["dropped"])

    def test_hands_need_leave_and_a_plain_send(self):
        fake, plugin = started()
        msgs = []
        plugin.on_message(msgs.append)
        fake.hear(b"x", "K7ABC", hands={"round": 5, "delay_s": 5, "channels": 8})
        fake.pump()
        self.assertFalse(msgs[0].hands.can_raise)
        self.assertEqual(msgs[0].hands.why, "no_hands")
        out = plugin.send(b"\x01", hands=True)
        fake.pump()
        self.assertEqual((out.reason, out.retry), ("no_hands", "no"))
        fake.set_hands(True)
        fake.pump()
        for kwargs in ({"hands": {"delay_s": 2}}, {"hands": {"channels": 10}}, {"hands": True, "sealed": True}):
            out = plugin.send(b"\x01", **kwargs)
            fake.pump()
            self.assertEqual(out.reason, "bad_hands", kwargs)
        with self.assertRaises(ValueError):
            plugin.send(b"\x01", hands={"delay": 5})
        fake.hands_here = False
        out = plugin.send(b"\x01", hands=True)
        fake.pump()
        self.assertEqual((out.reason, out.retry), ("hands_unavailable", "when_ready"))

    def test_a_window_never_rides_along(self):
        fake, plugin = started(hands=True, auto=False)
        out = plugin.send(b"\x01", hands=True)
        fake.pump()
        fake.chat_line()
        fake.pump()
        self.assertEqual(out.state, "queued")
        fake.transmit()
        fake.pump()
        self.assertEqual(out.state, "transmitted")
        self.assertIsNotNone(fake.sent[0].round)

    def test_channels_follow_the_core(self):
        # The same picks as protocol::appHandChannel (PluginHandsTest.cpp).
        self.assertEqual([hand_channel("K7ABC", 0xF000, 1, w) for w in (8, 20, 40)], [7, 15, 15])
        self.assertEqual(hand_tag("AG7EW", 0xF000, 1), 45)
        self.assertEqual(hand_channel("VE3XYZ", 3, 513, 40), 36)
        self.assertEqual(hand_tag("VE3XYZ", 3, 513), 218)
        self.assertEqual([hand_channel("K7ABC", 0xF000, 1, w) for w in (8, 20, 40)],
                         [hand_channel("k7abc", 0xF000, 1, w) for w in (8, 20, 40)])
        self.assertTrue(all(0 <= hand_channel("W1AW", 3, r, 40) < 40 for r in range(1, 50)))


class Message_without_window:
    pass


class Tabs(unittest.TestCase):
    def setUp(self):
        self.fake, self.plugin = started()
        self.events = []
        p = self.plugin
        p.on_pointer(lambda e: self.events.append(("pointer", e.what, e.button, e.x, e.y)))
        p.on_key(lambda k: self.events.append(("key", k.key, k.text)))
        p.on_control(lambda tab, c, v, what: self.events.append(("control", tab, c, v, what)))
        p.on_tab_closed(lambda tab: self.events.append(("closed", tab)))

    def open(self):
        self.plugin.open_tab("game", "Game", toolbar=[
            ui.choice("tool", [ui.option("pen", "Pen"), ui.option("red", colour="#d62728", tip="red")],
                      value="pen"),
            ui.stretch(),
            ui.menu("board", "Board", [ui.item("lock", "Lock", checked=False), ui.separator(),
                                       ui.item("close", "Close", enabled=False)]),
            ui.button("send", "Send now", enabled=False),
        ], side=[ui.label("Who"), ui.check("who:K7ABC", "K7ABC", True),
                 ui.slider("zoom", 1, 4, value=2, step=0.5, live=True),
                 ui.rows("moves", [ui.row("1", "e4"), ui.row("2", "e5")], follow=True)],
            bottom=[ui.entry("say", placeholder="Say something", live=True)],
            status="Your move", canvas=ui.canvas(background="#e4e4e4", layers=["board", "live"], keys=True))
        self.fake.pump()

    def test_hello_says_tabs(self):
        self.assertTrue(self.plugin.has_tabs)

    def test_light_or_dark(self):
        self.assertFalse(self.plugin.theme.dark)
        self.assertEqual(self.plugin.theme.window, "#ffffff")
        heard = []
        self.plugin.on_theme(lambda t: heard.append(t))
        seen = []

        @self.plugin.on_paint
        def paint(canvas):
            seen.append(canvas.theme.dark)
            # Named colours follow the theme without the plugin reading it.
            canvas.pen("@text", 2)
            canvas.brush("@window")
            canvas.rect(0, 0, 10, 10)

        self.plugin.open_tab("game", "Game", canvas=ui.canvas(background="@face"))
        self.fake.pump()
        self.assertEqual(self.fake.errors, [])
        ops = self.fake.paint("game")
        self.assertEqual(ops[0], ["pen", "@text", 2])
        self.fake.set_theme(dark=True, window="#1e1e1e")
        self.fake.pump()
        self.assertTrue(self.plugin.theme.dark)
        self.assertEqual(self.plugin.theme.window, "#1e1e1e")
        self.assertEqual([t.dark for t in heard], [True])
        self.fake.paint("game")
        self.assertEqual(seen, [False, True])
        # A name Ragtime doesn't know is refused, as Ragtime refuses it.
        self.plugin.on_paint(lambda c: c.pen("@paper"))
        with self.assertRaises(AssertionError):
            self.fake.paint("game")

    def test_a_table(self):
        table = ui.table("logs", ["Call", ui.column("QSOs", "right")],
                         [ui.cells("w1aw", "W1AW", 12), ui.cells("k7abc", "K7ABC", 3)], value="w1aw")
        self.assertEqual(table["columns"], [{"label": "Call"}, {"label": "QSOs", "align": "right"}])
        self.plugin.open_tab("log", "Log", side=[table])
        self.fake.pump()
        self.assertEqual(self.fake.errors, [])
        self.fake.control("log", "logs", "k7abc", what="menu")
        self.fake.pump()
        self.assertEqual(self.events[-1], ("control", "log", "logs", "k7abc", "menu"))
        # A row with no cells, or a table with no columns, is refused.
        self.plugin.update_tab("log", side=[{"kind": "table", "id": "logs", "columns": ["A"], "rows": [{"id": "x"}]}])
        self.plugin.update_tab("log", side=[{"kind": "table", "id": "logs", "columns": []}])
        self.fake.pump()
        self.assertEqual(len(self.fake.errors), 2)

    def test_a_tab_opens_and_updates(self):
        self.open()
        self.assertEqual(self.fake.errors, [])
        self.assertEqual(self.fake.tabs["game"]["title"], "Game")
        self.assertIn("game", self.plugin.open_tabs)
        self.plugin.update_tab("game", status="Their move", toolbar=[ui.button("send", "Send now")])
        self.fake.pump()
        self.assertEqual(self.fake.tabs["game"]["status"], "Their move")
        self.assertEqual(len(self.fake.tabs["game"]["side"]), 4)       # left as it was
        self.assertTrue(self.fake.find_control("game", "send").get("enabled", True))

    def test_a_bad_layout_is_refused(self):
        refused = []
        self.plugin.open_tab("bad/id", "Bad", on_error=refused.append)
        self.plugin.open_tab("ok", "", on_error=refused.append)
        self.plugin.open_tab("ok2", "Ok", toolbar=[{"kind": "button"}], on_error=refused.append)
        self.plugin.open_tab("ok3", "Ok", canvas=ui.canvas(layers=["a", "a"]), on_error=refused.append)
        self.fake.pump()
        self.assertEqual(len(refused), 4)
        self.assertEqual(self.fake.tabs, {})
        self.assertEqual(self.plugin.open_tabs, set())

    def test_paint_answers_with_the_ops_drawn(self):
        self.open()
        asked = []

        @self.plugin.on_paint
        def paint(c):
            asked.append((c.tab, c.layer, c.width, c.height, c.pixel_ratio))
            if c.layer == "board":
                c.brush("#ffffff")
                c.pen("#bbbbbb", 1)
                c.rect(0, 0, c.width, c.height)
                c.pen("#d62728", 4.25, dash=(6, 4), cap="butt")
                c.lines([(0, 0), (10.123, 20), (30, 40)])
                with c.saved():
                    c.translate(5, 5)
                    c.rotate(0.5)
                    c.font(18, italic=True)
                    c.text(1, 2, "Hello", anchor="c")
                c.brush(linear(0, 0, 100, 0, [(0, "#000"), (1, "#fff")]))
                c.circle(50, 50, 10)

        ops = self.fake.paint("game", "board", 640, 480, 2.0)
        self.assertEqual(asked, [("game", "board", 640.0, 480.0, 2.0)])
        self.assertEqual(ops[0], ["brush", "#ffffff"])
        self.assertEqual(ops[3], ["pen", "#d62728", 4.25, {"dash": [6, 4], "cap": "butt"}])
        self.assertEqual(ops[4], ["lines", [0, 0, 10.12, 20, 30, 40]])
        self.assertIn(["text", 1, 2, "Hello", "c"], ops)
        self.assertEqual(ops[-1], ["ellipse", 40, 40, 20, 20])
        self.assertEqual(self.fake.paint("game", "live"), [])

    def test_a_paint_that_raises_is_an_error(self):
        self.open()
        self.plugin.on_paint(lambda c: 1 / 0)
        rid = self.fake.request("tab.paint", {"tab": "game", "layer": "board", "width": 10, "height": 10})
        self.fake.pump()
        self.assertEqual(self.fake.answers[rid]["code"], -32603)

    def test_ops_ragtime_would_refuse(self):
        self.assertIsNone(check_ops([["push"], ["pen", None], ["pop"]]))
        self.assertIsNotNone(check_ops([["pop"]]))
        self.assertIsNotNone(check_ops([["lines", [1, 2, 3]]]))
        self.assertIsNotNone(check_ops([["pen", "red"]]))
        self.assertIsNotNone(check_ops([["text", 0, 0, "x", "middle"]]))
        self.assertIsNotNone(check_ops([["splat"]]))

    def test_the_operator_uses_the_tab(self):
        self.open()
        f = self.fake
        f.drag("game", [(1, 2), (3, 4)])
        f.pointer("game", "down", 5, 6, button="right")
        f.key("game", "Left")
        f.key("game", "a", text="a")
        f.control("game", "tool", "red")
        f.control("game", "who:K7ABC", False)
        f.control("game", "zoom", 3.5, what="done")
        f.control("game", "moves", "2", what="open")
        f.control("game", "say", "hello", what="done")
        with self.assertRaises(AssertionError):
            f.control("game", "send")       # greyed
        f.close_tab("game")
        f.pump()
        self.assertEqual(self.events, [
            ("pointer", "down", "left", 1.0, 2.0), ("pointer", "move", "left", 3.0, 4.0),
            ("pointer", "up", "left", 3.0, 4.0), ("pointer", "down", "right", 5.0, 6.0),
            ("key", "Left", ""), ("key", "a", "a"),
            ("control", "game", "tool", "red", ""), ("control", "game", "who:K7ABC", False, ""),
            ("control", "game", "zoom", 3.5, "done"), ("control", "game", "moves", "2", "open"),
            ("control", "game", "say", "hello", "done"), ("closed", "game")])
        self.assertNotIn("game", self.plugin.open_tabs)

    def test_refresh_images_and_the_bell(self):
        self.open()
        self.plugin.refresh("game", "live")
        self.plugin.refresh("game")
        self.plugin.refresh("game", "nope")
        self.plugin.set_image("logo", b"\x89PNG\r\n\x1a\nfake")
        self.plugin.bell()
        self.fake.pump()
        self.assertEqual(self.fake.refreshed, [("game", ["live"]), ("game", [])])
        self.assertEqual(self.fake.errors, [("tab.refresh", -32602)])    # a notification: no answer
        self.assertTrue(self.fake.images["logo"].startswith(b"\x89PNG"))
        self.assertEqual(self.fake.bells, 1)

    def test_forms_confirms_and_popups(self):
        got = []
        self.plugin.ask("Pin", fields=[ui.text_field("note", "Note", value="here"),
                                       ui.check_field("pin", "Pin it"),
                                       ui.text_field("loc", "Locator", when=("pin", True)),
                                       ui.choice_field("home", [ui.option("net", "D2G"), ui.option("ragchew", "Ragchew")],
                                                       value="net"),
                                       ui.note_field("Seals cost airtime.")],
                        on_answer=got.append)
        self.plugin.confirm("Close it?", ok="Close", on_answer=got.append)
        self.plugin.popup([ui.item("hide", "Hide"), ui.separator(), ui.item("send", "Send now")],
                          on_pick=got.append)
        self.plugin.popup([ui.item("x", "X")], on_pick=got.append)     # a fourth: busy
        self.fake.pump()
        self.assertEqual(len(self.fake.asks), 3)
        self.assertEqual(got, [None])           # refused: picked nothing
        form = self.fake.asks[0]
        self.assertEqual(form.field("loc")["when"], {"field": "pin", "is": True})
        self.fake.answer_ask({"pin": True, "loc": "CN85"})
        self.fake.cancel_ask()
        self.fake.pick("send")
        self.fake.pump()
        self.assertEqual(got[1:], [{"note": "here", "pin": True, "loc": "CN85", "home": "net"}, False, "send"])

    def test_measure(self):
        sizes = []
        self.plugin.measure(["W1AW", ""], size=20, bold=True, on_result=sizes.append)
        self.fake.pump()
        self.assertEqual(len(sizes[0]), 2)
        self.assertGreater(sizes[0][0][0], 0)
        self.assertEqual(sizes[0][1][0], 0)

    def test_requests_from_another_thread(self):
        import threading

        done = []
        t = threading.Thread(target=lambda: [self.plugin.note("from a thread %d" % i) for i in range(50)])
        t.start()
        t.join()
        self.fake.pump()
        done.extend(n for n in self.fake.notes)
        self.assertEqual(len(done), 50)

    def test_canvas_numbers_stay_short(self):
        c = Canvas("t", "main", 10, 10)
        c.line(1.0, 2.5, 3.333333, 4)
        self.assertEqual(c.ops, [["lines", [1, 2.5, 3.33, 4]]])


class RealProcess(unittest.TestCase):
    """The stdio wire, with Hello in a child process."""

    def test_hello_over_stdio(self):
        script = os.path.join(PACKAGE_ROOT, "examples", "hello", "hello.py")
        env = dict(os.environ, PYTHONPATH=PACKAGE_ROOT, RAGTIME_PLUGIN_API="1")
        proc = subprocess.Popen([sys.executable, "-c",
                                 "import runpy, sys; print('a stray print'); "
                                 "sys.argv = [sys.argv[1]]; runpy.run_path(sys.argv[0], run_name='__main__')",
                                 script],
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        try:
            def read():
                line = proc.stdout.readline()
                self.assertTrue(line.endswith(b"\n"), line)
                return json.loads(line)

            def write(obj):
                proc.stdin.write((json.dumps(obj) + "\n").encode())
                proc.stdin.flush()

            # The stray print comes before the plugin has the wire, so it
            # still lands on stdout; once running, prints go to stderr.
            first = proc.stdout.readline()
            self.assertEqual(first, b"a stray print\n")
            m = read()
            self.assertEqual((m["method"], m["params"]["app"]), ("hello", 0xF000))
            write({"jsonrpc": "2.0", "id": m["id"], "result": {
                "api": 1, "ragtime": "test", "call": "AG7EW", "locator": "",
                "max_data": {"broadcast": 32, "session": 32}}})
            m = read()
            self.assertEqual(m["method"], "menu.set")
            write({"jsonrpc": "2.0", "id": m["id"], "result": {}})
            write({"jsonrpc": "2.0", "id": "p1", "method": "ping"})
            self.assertEqual(read(), {"jsonrpc": "2.0", "id": "p1", "result": {}})
            write({"jsonrpc": "2.0", "method": "menu.invoked",
                   "params": {"item": "hello", "call": "K7ABC", "from": "stations"}})
            m = read()
            self.assertEqual(m["method"], "send")
            self.assertEqual(m["params"], {"path": "broadcast", "data": "AQ==", "to": "K7ABC",
                                           "notice": "says hello"})
            write({"jsonrpc": "2.0", "id": "s1", "method": "shutdown"})
            self.assertEqual(read(), {"jsonrpc": "2.0", "id": "s1", "result": {}})
            proc.stdin.close()
            self.assertEqual(proc.wait(timeout=10), 0)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.stdout.close()
            proc.stderr.close()

    def test_prints_inside_a_plugin_go_to_its_log(self):
        code = (
            "from ragtime_plugin import Plugin\n"
            "p = Plugin(app=61440, name='P', version='1')\n"
            "p.on_ready(lambda: print('ready, printed'))\n"
            "raise SystemExit(p.run())\n"
        )
        env = dict(os.environ, PYTHONPATH=PACKAGE_ROOT)
        proc = subprocess.Popen([sys.executable, "-c", code], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        hello_line = json.loads(proc.stdout.readline())
        answer = {"jsonrpc": "2.0", "id": hello_line["id"], "result": {
            "api": 1, "ragtime": "test", "call": "AG7EW", "locator": "",
            "max_data": {"broadcast": 229, "session": 4096}}}
        out, err = proc.communicate((json.dumps(answer) + "\n").encode(), timeout=10)
        self.assertEqual(proc.returncode, 0)
        self.assertEqual(out, b"")
        self.assertIn(b"ready, printed", err)


if __name__ == "__main__":
    unittest.main()
