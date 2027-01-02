"""Telautograph's tests: the bytes, the board, keeping boards on disk, and
the plugin against the SDK's FakeRagtime, and its tabs as the fake shows
them. No window is opened."""

import math
import os
import random
import re
import shutil
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
PLUGIN = os.path.dirname(HERE)
SDK = os.path.join(os.path.expanduser("~"), "Documents", "GitHub", "ragtime", "plugins", "python")
if not os.path.isdir(SDK):
    SDK = os.path.dirname(PLUGIN)             # plugins/python: ragtime_plugin
sys.path.insert(0, PLUGIN)
sys.path.insert(0, SDK)

from ragtime_plugin import FakeRagtime, Plugin, advance, pair, pump, start_session  # noqa: E402
from ragtime_plugin.plugin import RpcError  # noqa: E402
from telautograph import coding, hamtext, hamtext_table  # noqa: E402
from telautograph.app import (QUIET_S, QUIET_SESSION_S, REQUEST_GAP_S, TALLY_QUIET_S,  # noqa: E402
                              TALLY_QUIET_SESSION_S, TALLY_RIDE_S, Telautograph)
from telautograph.bits import pack_call, pack_locator, unpack_locator  # noqa: E402
from telautograph.coding import Batch, Copies, Entry, Have, Invite, Ref, Request, Tally  # noqa: E402
from telautograph.model import Board  # noqa: E402
from telautograph.simplify import simplify, split  # noqa: E402
from telautograph import received  # noqa: E402
from telautograph.store import Store  # noqa: E402
from telautograph.tabs import BOARDS, LAMPS, TabsView  # noqa: E402

def _png(width=2, height=2, rgb=(220, 60, 40)):
    """A tiny real PNG: magic, IHDR, IDAT (zlib of filter-0 scanlines), IEND."""
    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff))
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    raw = b"".join(b"\x00" + bytes(rgb) * width for _ in range(height))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


REPO = os.path.dirname(os.path.dirname(os.path.dirname(PLUGIN)))
TABLE_H = os.path.join(REPO, "core", "include", "ragtime", "text", "HamTextTable.h")


class HamText(unittest.TestCase):
    def test_the_same_table_as_ragtime(self):
        if not os.path.exists(TABLE_H):
            self.skipTest("not in Ragtime's checkout")
        with open(TABLE_H, encoding="utf-8") as f:
            h = f.read()
        phrases = re.findall(r'^\s*"((?:[^"\\]|\\.)*)",', re.search(r"PHRASES\[\] = \{(.*?)\};", h, re.S).group(1),
                             re.M)
        body = re.search(r"SYMBOL_BITS\[[^\]]*\] = \{(.*?)\};", h, re.S).group(1)
        bits = [int(n) for line in body.splitlines() for n in re.findall(r"\d+", line.split("//")[0])]
        self.assertEqual(hamtext_table.PHRASES, phrases)
        self.assertEqual(hamtext_table.SYMBOL_BITS, bits)

    def test_the_same_bytes_as_ragtime(self):
        # Coded by core/src/text/HamText.cpp.
        for text, coded in (("73 de W1AW", "088873ea531f"),
                            ("Antenna here, thanks!", "4d48ed297118782a1d"),
                            ("héllo", "680270c026a6b5c0")):
            self.assertEqual(hamtext.encode(text).hex(), coded)
            self.assertEqual(hamtext.decode(bytes.fromhex(coded)), text)

    def test_any_text_comes_back(self):
        rng = random.Random(4)
        for _ in range(200):
            text = "".join(chr(rng.choice([rng.randrange(32, 127), rng.randrange(160, 0x2FF)]))
                           for _ in range(rng.randrange(0, 30)))
            self.assertEqual(hamtext.decode(hamtext.encode(text)), text)


class Bits(unittest.TestCase):
    def test_callsigns_as_ragtime_packs_them(self):
        self.assertEqual(pack_call("AG7EW").hex(), "077a22d8")    # AG7, EW + end
        self.assertEqual(len(pack_call("VE7/KC2ABC")), 8)

    def test_locators(self):
        for loc in ("CN85", "CN85pm", "AA00aa", "RR99xx"):
            self.assertEqual(unpack_locator(pack_locator(loc)), loc)
        self.assertEqual(pack_locator("ZZ99"), 0)
        self.assertLess(pack_locator("RR99xx"), 1 << 25)


def stroke(n, start=(100, 100), step=(3, 2), colour=1, width=1):
    pts = [(start[0] + i * step[0], start[1] + i * step[1] + (i % 2)) for i in range(n)]
    return Entry(coding.STROKE, colour=colour, width=width, points=pts)


class Coding(unittest.TestCase):
    def test_every_kind_comes_back(self):
        entries = [
            stroke(10),
            Entry(coding.STROKE, colour=7, width=3, points=[(0, 0), (1023, 767), (500, 300), (502, 301)]),
            Entry(coding.STROKE, colour=2, width=0, points=[(5, 5)]),
            Entry(coding.SHAPE, colour=3, width=2, shape=coding.ARROW, points=[(10, 20), (300, 400)]),
            Entry(coding.TEXT, colour=4, size=2, points=[(50, 60)], text="Antenna here"),
            Entry(coding.PIN, points=[(70, 80)], text="Mast", locator="CN85pm"),
            Entry(coding.PIN, points=[(71, 81)], text=""),
            Entry(coding.ERASE, refs=[(3, 0), (65535, 63)]),
            Entry(coding.MOVE, refs=[(2, 5)], dx=-1024, dy=1023),
            Entry(coding.HIDE, target=Ref("K7ABC", 9, 4)),
            Entry(coding.OPEN, text="Field Day antenna", locator="CN85", sealed=True),
            Entry(coding.LOCK, locked=False),
            Entry(coding.CLOSE),
            Entry(coding.PLACE, locator=""),
        ]
        data = coding.encode_batch(Batch("AG7EW", 3, 17, entries))
        self.assertEqual(data[0], coding.BATCH)
        self.assertEqual(coding.decode(data), Batch("AG7EW", 3, 17, entries))

    def test_what_it_costs(self):
        # The design's figures: a 10-point stroke about 13 bytes, a shape about 6.
        self.assertLessEqual(coding.entry_bits(stroke(10)), 14 * 8)
        shape = Entry(coding.SHAPE, colour=1, shape=coding.BOX, points=[(1, 2), (300, 200)])
        self.assertLessEqual(coding.entry_bits(shape), 7 * 8)
        self.assertEqual(coding.header_bytes("AG7EW"), 9)

    def test_packing_fills_records(self):
        entries = [stroke(10, start=(10 * i, 5 * i)) for i in range(40)]
        batches = coding.pack("AG7EW", 1, 5, entries, 225)
        self.assertGreater(len(batches), 1)
        self.assertEqual([b.batch for b in batches], list(range(5, 5 + len(batches))))
        self.assertEqual(sum(len(b.entries) for b in batches), 40)
        for b in batches:
            self.assertLessEqual(len(coding.encode_batch(b)), 225)
        # About fifteen strokes to a record.
        self.assertGreaterEqual(len(batches[0].entries), 14)

    def test_a_cut_batch_keeps_what_came_before(self):
        data = coding.encode_batch(Batch("AG7EW", 1, 1, [stroke(5), stroke(30)]))
        b = coding.decode(data[:19])
        self.assertEqual(len(b.entries), 1)
        self.assertIsNone(coding.decode(b"\x09rest"))
        self.assertIsNone(coding.decode(b""))

    def test_zero_padding_ends_a_batch(self):
        data = coding.encode_batch(Batch("AG7EW", 1, 1, [stroke(2)]))
        self.assertEqual(len(coding.decode(data + b"\x00\x00").entries), 1)


class Simplify(unittest.TestCase):
    def test_a_straight_line_is_its_ends(self):
        self.assertEqual(simplify([(i, 2 * i) for i in range(50)]), [(0, 0), (49, 98)])

    def test_a_corner_is_kept(self):
        path = [(i, 0) for i in range(20)] + [(19, j) for j in range(1, 20)]
        self.assertEqual(simplify(path), [(0, 0), (19, 0), (19, 19)])

    def test_long_paths_split(self):
        parts = split(list(range(150)), 64)
        self.assertEqual([len(p) for p in parts], [64, 64, 24])
        self.assertEqual(parts[1][0], parts[0][-1])


def board_with(*batches):
    b = Board("AG7EW", 1)
    for author, time, batch in batches:
        b.add(author, time, batch)
    return b


def B(n, *entries, owner="AG7EW"):
    return Batch(owner, 1, n, list(entries))


OPEN = Entry(coding.OPEN, text="Antennas")


class Boards(unittest.TestCase):
    def test_open_and_draw(self):
        b = board_with(("AG7EW", 100, B(1, OPEN)), ("AG7EW", 110, B(2, stroke(3), stroke(4))),
                       ("K7ABC", 105, B(1, stroke(5))))
        self.assertEqual(b.title, "Antennas")
        self.assertEqual([d.ref.key() for d in b.live()],
                         [("K7ABC", 1, 0), ("AG7EW", 2, 0), ("AG7EW", 2, 1)])
        self.assertEqual(b.authors(), ["K7ABC", "AG7EW"])
        self.assertEqual(b.next_batch("AG7EW"), 3)
        self.assertEqual(b.heard_of("K7ABC"), (1, 1))

    def test_any_order_heard_gives_the_same_board(self):
        batches = [("AG7EW", 100, B(1, OPEN)),
                   ("K7ABC", 101, B(1, stroke(3))),
                   ("AG7EW", 102, B(2, stroke(4))),
                   ("K7ABC", 103, B(2, Entry(coding.MOVE, refs=[(1, 0)], dx=5, dy=-5))),
                   ("K7ABC", 104, B(3, Entry(coding.ERASE, refs=[(1, 0)]))),
                   ("AG7EW", 105, B(3, Entry(coding.LOCK)))]

        def shown(order):
            b = board_with(*order)
            return [(d.ref.key(), d.points) for d in b.live()], b.locked

        want = shown(batches)
        for seed in range(10):
            mixed = list(batches)
            random.Random(seed).shuffle(mixed)
            self.assertEqual(shown(mixed), want)

    def test_only_authors_erase_and_move_their_own(self):
        b = board_with(("AG7EW", 100, B(1, OPEN, stroke(3))),
                       ("K7ABC", 101, B(1, Entry(coding.ERASE, refs=[(1, 1)]),
                                         Entry(coding.MOVE, refs=[(1, 1)], dx=9, dy=9))))
        d = b.find(Ref("AG7EW", 1, 1))
        self.assertIsNotNone(d)
        self.assertEqual(d.points, stroke(3).points)
        b.add("AG7EW", 102, B(2, Entry(coding.MOVE, refs=[(1, 1)], dx=10, dy=0)))
        self.assertEqual(b.find(Ref("AG7EW", 1, 1)).points[0], (110, 100))
        b.add("AG7EW", 103, B(3, Entry(coding.ERASE, refs=[(1, 1)])))
        self.assertEqual(b.live(), [])

    def test_the_owner_hides_locks_and_closes(self):
        b = board_with(("AG7EW", 100, B(1, OPEN)), ("K7ABC", 101, B(1, stroke(3))),
                       ("W1AW", 102, B(1, Entry(coding.LOCK), Entry(coding.HIDE, target=Ref("AG7EW", 1, 0)))))
        self.assertFalse(b.locked)                      # W1AW isn't the owner
        b.add("AG7EW", 103, B(2, Entry(coding.HIDE, target=Ref("K7ABC", 1, 0)), Entry(coding.LOCK)))
        self.assertEqual(b.live(), [])
        self.assertTrue(b.locked)
        b.add("K7ABC", 104, B(2, stroke(4)))            # after the lock: greyed, never drawn
        self.assertEqual(len(b.after_lock()), 1)
        self.assertEqual(b.live(), [])
        b.add("AG7EW", 105, B(3, stroke(5), Entry(coding.CLOSE)))
        b.add("AG7EW", 106, B(4, stroke(6)))            # after the close: nothing
        self.assertTrue(b.closed)
        self.assertEqual([d.ref.key() for d in b.live()], [("AG7EW", 3, 0)])

    def test_a_late_open_and_another_board(self):
        b = Board("AG7EW", 1)
        self.assertFalse(b.add("AG7EW", 1, Batch("AG7EW", 2, 1, [OPEN])))
        self.assertTrue(b.add("K7ABC", 101, B(1, stroke(3))))
        self.assertFalse(b.add("K7ABC", 101, B(1, stroke(3))))  # held already
        self.assertFalse(b.opened)
        b.add("AG7EW", 100, B(1, OPEN))
        self.assertTrue(b.opened)
        self.assertEqual(len(b.live()), 1)


class Disk(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.dir)

    def test_a_board_read_back_is_the_same(self):
        store = Store(self.dir)
        b = Board("AG7EW", 1)
        for author, time, batch in (("AG7EW", 100, B(1, OPEN)), ("K7ABC", 101, B(1, stroke(3)))):
            b.add(author, time, batch)
            store.append(b, author, time, coding.encode_batch(batch))
        with open(os.path.join(self.dir, "AG7EW_1.board"), "a") as f:
            f.write('{"torn')
        again = Store(self.dir).load_all()
        self.assertEqual(len(again), 1)
        self.assertEqual(again[0].title, "Antennas")
        self.assertEqual([d.ref.key() for d in again[0].live()], [("K7ABC", 1, 0)])

    def test_the_background_is_kept_on_disk(self):
        store = Store(self.dir)
        b = Board("AG7EW", 1)
        store.note(b, background="x.png")
        again = Store(self.dir).load_all()
        self.assertEqual(len(again), 1)
        self.assertEqual(again[0].background, "x.png")
        store.note(b, background="")
        again = Store(self.dir).load_all()
        self.assertEqual(again[0].background, "")


class Clock:
    def __init__(self, fake):
        self.fake = fake

    def __call__(self):
        return self.fake.clock.wall_start + self.fake.clock.now


class View:
    def __init__(self):
        self.shown = []
        self.asked = []
        self.changes = 0
        self.requests = []
        self.deleted = []

    def show(self, board):
        self.shown.append(board)

    def ask_new_board(self, call):
        self.asked.append(call)

    def board_changed(self, board):
        self.changes += 1

    def request_heard(self, board, call):
        self.requests.append((board.key, call))

    def board_deleted(self, board):
        self.deleted.append(board.key)


class Plugged(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.fake = FakeRagtime(call="AG7EW", app=3)
        self.plugin = Plugin(app=3, name="Telautograph", version="0.1")
        self.app = Telautograph(self.plugin, Store(self.dir), clock=Clock(self.fake))
        self.view = View()
        self.app.views.append(self.view)
        self.fake.attach(self.plugin)
        self.fake.pump()

    def tearDown(self):
        shutil.rmtree(self.dir)

    def test_its_menu(self):
        self.assertEqual([i["id"] for i in self.fake.menu], ["new", "boards"])
        self.fake.invoke_menu("new", "K7ABC")
        self.fake.invoke_menu("boards", "K7ABC")
        self.fake.pump()
        self.assertEqual(self.view.asked, ["K7ABC"])
        self.assertEqual(self.view.shown, [None])

    def test_a_board_drawn_and_kept(self):
        board = self.app.new_board("Field Day", locator="CN85")
        self.fake.pump()
        self.assertEqual(board.title, "Field Day")
        self.assertEqual(board.locator, "CN85")
        self.assertEqual(self.fake.menu[1]["items"][0], {"id": "open:AG7EW:1", "label": "Field Day"})

        # Strokes wait until the operator stops drawing for QUIET_S.
        path = [(100 + i, 200 + 30 * math.sin(i / 40.0)) for i in range(200)]
        self.app.stroke(board, path, colour=1, width=1)
        self.assertEqual(len(self.app.waiting(board)), 1)
        self.assertGreater(self.app.waiting_bytes(board), 0)
        self.fake.advance(QUIET_S - 1)
        self.app.add(board, Entry(coding.SHAPE, shape=coding.BOX, points=[(1, 1), (50, 50)]))
        self.fake.advance(QUIET_S - 1)
        self.assertEqual(len(self.app.waiting(board)), 2)
        self.fake.advance(2)
        self.assertEqual(self.app.waiting(board), [])
        self.assertEqual(len(board.live()), 2)
        self.assertEqual(board.next_batch("AG7EW"), 3)

        # Erase one, take back one not yet sent.
        ref = board.live()[1].ref
        self.app.erase(board, [ref, Ref("K7ABC", 1, 0)])
        extra = self.app.add(board, Entry(coding.TEXT, points=[(5, 5)], text="gone")) and \
            self.app.waiting(board)[-1]
        self.assertTrue(self.app.drop_pending(board, extra))
        self.app.send_now(board)
        self.assertEqual(len(board.live()), 1)
        self.assertGreater(self.view.changes, 0)

        # Each batch went on D2G, a record each.
        self.fake.pump()
        self.assertEqual([s.path for s in self.fake.sent], ["broadcast"] * board.heard_of("AG7EW")[0])
        self.assertTrue(all(isinstance(coding.decode_any(s.data), Batch) for s in self.fake.sent))
        self.assertEqual(board.unsent, set())

        # And it all comes back from the disk.
        again = Store(self.dir).load_all()[0]
        self.assertEqual([d.ref for d in again.live()], [d.ref for d in board.live()])

    def test_what_waits_shows_its_erases_and_moves(self):
        board = self.app.new_board("Shown")
        self.app.add(board, stroke(3))
        self.app.add(board, stroke(4, start=(300, 300)))
        self.app.send_now(board)
        first, second = [d.ref for d in board.live()]
        self.app.erase(board, [first])
        self.app.move(board, second, 10, 0)
        new = stroke(2, start=(500, 500))
        self.app.add(board, new)
        shown = self.app.shown(board)
        self.assertEqual([(d.ref.key()[:2], waiting) for d, waiting in shown],
                         [(("AG7EW", 2), False), (("AG7EW", 3), True)])
        self.assertEqual(shown[0][0].points[0], (310, 300))
        self.assertIs(shown[1][0].entry, new)
        self.assertEqual(len(board.live()), 2)      # nothing changed until it goes

    def test_shutdown_keeps_what_waits(self):
        board = self.app.new_board("Quick")
        self.app.stroke(board, [(0, 0), (10, 10)], 0, 0)
        self.fake.shutdown()
        self.assertEqual(Store(self.dir).load_all()[0].heard_of("AG7EW"), (2, 2))

    def test_a_locked_board_takes_only_the_owners(self):
        b = Board("K7ABC", 4)
        b.add("K7ABC", 100, Batch("K7ABC", 4, 1, [OPEN, Entry(coding.LOCK)]))
        self.app.boards[b.key] = b
        self.assertFalse(self.app.add(b, stroke(3)))
        mine = self.app.new_board("Mine")
        self.app.set_locked(mine, True)
        self.assertTrue(self.app.add(mine, stroke(3)))


class InTabs(unittest.TestCase):
    """Telautograph's tabs, with the fake playing the operator."""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.fake = FakeRagtime(call="AG7EW", locator="CN85pm", app=3, seals=True)
        self.plugin = Plugin(app=3, name="Telautograph", version="0.2")
        self.app = Telautograph(self.plugin, Store(self.dir), clock=Clock(self.fake))
        self.view = TabsView(self.plugin, self.app)
        self.app.views.append(self.view)
        self.fake.attach(self.plugin)
        self.fake.pump()
        self.images = os.path.join(self.dir, "received")
        os.makedirs(self.images)
        self._default_folder = received.default_folder
        received.default_folder = lambda: self.images
        with open(os.path.join(self.images, "logo.png"), "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + b"\x00" * 100)

    def tearDown(self):
        received.default_folder = self._default_folder
        shutil.rmtree(self.dir)

    def open_board(self, title="Field Day"):
        board = self.app.new_board(title)
        self.view.show(board)
        self.fake.pump()
        tab = self.view._by_key[board.key]
        self.fake.paint(tab, "board", 1024, 768)        # as Ragtime shows it: 1 to 1
        return board, tab

    def kinds(self, ops):
        return [op[0] for op in ops]

    def test_show_opens_the_boards_tab(self):
        self.fake.raise_window()
        self.fake.pump()
        self.assertIn(BOARDS, self.fake.tabs)
        self.assertEqual(self.fake.errors, [])
        self.assertIsNone(self.fake.tabs[BOARDS]["canvas"])
        self.assertEqual(self.fake.find_control(BOARDS, "boards")["rows"], [])

    def test_a_new_board_from_the_form(self):
        self.fake.invoke_menu("new", "K7ABC")
        self.fake.pump()
        form = self.fake.asks[0]
        self.assertEqual(form.field("title")["value"], "Board with K7ABC")
        self.assertEqual(form.field("sealed")["when"], {"field": "home", "is": "net"})
        self.fake.answer_ask({"title": "Antennas", "pin": True, "locator": "CN8"})     # no good
        self.fake.pump()
        self.assertIn("4 or 6 characters", self.fake.asks[0].text)
        self.fake.answer_ask()
        self.fake.pump()
        again = self.fake.asks[0]
        self.assertEqual(again.field("title")["value"], "Antennas")      # what was typed stays
        self.fake.answer_ask({"locator": "CN85", "invite": False})
        self.fake.pump()
        board = self.app.boards[("AG7EW", 1)]
        self.assertEqual((board.title, board.locator), ("Antennas", "CN85"))
        tab = self.view._by_key[board.key]
        self.assertEqual(self.fake.tabs[tab]["title"], "Antennas")
        self.assertEqual(self.fake.tabs[tab]["canvas"]["layers"], ["board", "live"])

    def test_drawing_a_stroke(self):
        board, tab = self.open_board()
        self.fake.drag(tab, [(100, 100), (150, 120), (200, 180)])
        self.fake.pump()
        live = self.fake.paint(tab, "live", 1024, 768)
        self.assertEqual(live, [])          # nothing held: the stroke is on the board
        self.assertEqual(len(self.app.waiting(board)), 1)
        ops = self.fake.paint(tab, "board", 1024, 768)
        self.assertIn("lines", self.kinds(ops))
        last_line = max(i for i, op in enumerate(ops) if op[0] == "lines")
        pen = [op for op in ops[:last_line] if op[0] == "pen"][-1]
        self.assertEqual(pen[1], "#7f7f7f")     # black, tinted: not sent yet
        # The lamp in the corner: not confirmed yet, grey, with the stamp.
        self.assertIn(["brush", LAMPS["unconfirmed"]], ops)
        self.assertIn("%04X" % board.stamp(), [op[3] for op in ops if op[0] == "text"])
        self.assertIn("not confirmed yet", self.fake.tabs[tab]["status"])
        self.assertIn("stamp %04X" % board.stamp(), self.fake.tabs[tab]["status"])
        self.assertTrue(self.fake.find_control(tab, "send").get("enabled", True))
        self.assertIn("Waiting: 1", self.fake.tabs[tab]["status"])

    def test_the_live_layer_while_drawing(self):
        board, tab = self.open_board()
        self.fake.pointer(tab, "down", 100, 100)
        self.fake.pointer(tab, "move", 140, 130)
        self.fake.pump()
        self.assertIn((tab, ["live"]), self.fake.refreshed)
        live = self.fake.paint(tab, "live", 1024, 768)
        self.assertIn(["lines", [100, 100, 140, 130]], live)
        self.fake.pointer(tab, "up", 140, 130)
        self.fake.pump()
        self.assertEqual(self.fake.paint(tab, "live", 1024, 768), [])

    def test_tools_shapes_and_colours(self):
        board, tab = self.open_board()
        self.fake.control(tab, "tool", "box")
        self.fake.control(tab, "colour", "1")
        self.fake.control(tab, "width", "3")
        self.fake.drag(tab, [(10, 10), (60, 80)])
        self.fake.control(tab, "tool", "arrow")
        self.fake.drag(tab, [(200, 200), (300, 200)])
        self.fake.pump()
        self.assertEqual(self.fake.find_control(tab, "tool")["value"], "arrow")
        entries = self.app.waiting(board)
        self.assertEqual([(e.kind, e.shape, e.colour, e.width) for e in entries],
                         [(coding.SHAPE, coding.BOX, 1, 3), (coding.SHAPE, coding.ARROW, 1, 3)])
        ops = self.fake.paint(tab, "board", 1024, 768)
        self.assertIn("rect", self.kinds(ops))
        self.assertIn("polygon", self.kinds(ops))       # the arrow's head

    def test_text_and_pin_ask_first(self):
        board, tab = self.open_board()
        self.fake.control(tab, "tool", "text")
        self.fake.pointer(tab, "down", 50, 60)
        self.fake.pump()
        self.fake.answer_ask({"words": "CQ Field Day"})
        self.fake.control(tab, "tool", "pin")
        self.fake.pointer(tab, "down", 500, 400)
        self.fake.pump()
        self.fake.answer_ask({"note": "here"})
        self.fake.pump()
        kinds = [(e.kind, e.text) for e in self.app.waiting(board)]
        self.assertEqual(kinds, [(coding.TEXT, "CQ Field Day"), (coding.PIN, "here")])
        ops = self.fake.paint(tab, "board", 1024, 768)
        self.assertIn(["text", 50, 60, "CQ Field Day"], ops)
        self.assertIn(["text", 510, 400, "here", "w"], ops)

    def test_move_and_erase_what_waits(self):
        board, tab = self.open_board()
        self.fake.drag(tab, [(100, 100), (200, 100)])
        self.fake.control(tab, "tool", "move")
        self.fake.pointer(tab, "down", 150, 101)
        self.fake.pointer(tab, "move", 150, 151)
        self.fake.pump()
        board_ops = self.fake.paint(tab, "board", 1024, 768)
        self.assertNotIn("lines", self.kinds(board_ops))     # it is in the live layer while it moves
        self.assertIn(["translate", 0, 50], self.fake.paint(tab, "live", 1024, 768))
        self.fake.pointer(tab, "up", 150, 151)
        self.fake.pump()
        e = self.app.waiting(board)[0]
        self.assertEqual(e.points[0][1], 150)
        self.fake.control(tab, "tool", "erase")
        self.fake.pointer(tab, "down", 120, 150)
        self.fake.pump()
        self.assertEqual(self.app.waiting(board), [])

    def test_scaled_to_the_canvas(self):
        board, tab = self.open_board()
        ops = self.fake.paint(tab, "board", 612, 384)       # half size, centred across
        self.assertEqual(ops[2], ["rect", 50, 0, 512, 384])
        self.fake.drag(tab, [(50, 0), (306, 192)])
        self.fake.pump()
        self.assertEqual(self.app.waiting(board)[0].points[-1], (512, 384))

    def test_the_board_menu_and_popup(self):
        board, tab = self.open_board()
        self.fake.control(tab, "board", "lock")
        self.fake.pump()
        self.assertTrue(board.locked)
        items = self.fake.find_control(tab, "board")["items"]
        self.assertEqual(items[0]["label"], "Unlock")
        self.fake.drag(tab, [(10, 10), (20, 20)])
        self.fake.pointer(tab, "down", 400, 400, button="right")
        self.fake.pump()
        self.fake.pick("send")
        self.fake.pump()
        self.assertEqual(self.app.waiting(board), [])
        self.fake.control(tab, "board", "close")
        self.fake.pump()
        self.assertIn("Nobody can draw", self.fake.asks[0].text)
        self.fake.answer_ask()
        self.fake.pump()
        self.assertTrue(board.closed)

    def test_the_right_click_menu_has_the_board_items(self):
        board, tab = self.open_board()

        def right_click():
            self.fake.pointer(tab, "down", 400, 400, button="right")
            self.fake.pump()
            return [i["label"] for i in self.fake.asks[0].params["items"] if "label" in i]

        self.assertEqual(right_click(), ["Send now", "Lock", "Pin on Globus...", "Close the board",
                                          "Map my location...", "Use background...", "No background"])
        self.fake.pick(None)
        self.fake.pump()
        self.assertFalse(board.locked)
        right_click()
        self.fake.pick("lock")
        self.fake.pump()
        self.assertTrue(board.locked)
        self.assertEqual(self.fake.find_control(tab, "board")["items"][0]["label"], "Unlock")
        self.assertIn("Unlock", right_click())
        self.fake.pick("close")
        self.fake.pump()
        self.assertIn("Nobody can draw", self.fake.asks[0].text)
        self.fake.answer_ask()
        self.fake.pump()
        self.assertTrue(board.closed)

    def test_who_hides_here(self):
        board, tab = self.open_board()
        self.fake.drag(tab, [(10, 10), (20, 20)])
        self.fake.pump()
        self.app.send_now(board)
        self.fake.pump()
        self.assertEqual(self.fake.find_control(tab, "who:AG7EW")["checked"], True)
        self.fake.control(tab, "who:AG7EW", False)
        self.fake.pump()
        self.assertIn("AG7EW", self.app.hidden_here(board))
        self.assertNotIn("lines", self.kinds(self.fake.paint(tab, "board", 1024, 768)))

    def test_the_boards_tab_lists_and_opens(self):
        board, tab = self.open_board("Antennas")
        self.fake.close_tab(tab)
        self.fake.pump()
        self.assertEqual(self.view.boards, {})
        self.view.show(None)
        self.fake.pump()
        table = self.fake.find_control(BOARDS, "boards")
        self.assertEqual(table["kind"], "table")
        self.assertEqual([c["label"] for c in table["columns"]],
                         ["Board", "Owner", "Where", "Drew", "Marks", "Last", "State"])
        rows = table["rows"]
        self.assertEqual(rows[0]["id"], "AG7EW:1")
        self.assertEqual(rows[0]["cells"][:3], ["Antennas", "AG7EW", "D2G"])
        self.assertEqual(len(rows[0]["cells"]), len(table["columns"]))
        self.assertFalse(self.fake.find_control(BOARDS, "open").get("enabled", True))
        self.assertFalse(self.fake.find_control(BOARDS, "delete").get("enabled", True))
        self.fake.control(BOARDS, "boards", "AG7EW:1", what="pick")
        self.fake.pump()
        self.fake.control(BOARDS, "open")
        self.fake.pump()
        self.assertEqual(len(self.view.boards), 1)

    def test_deleting_a_board(self):
        board, tab = self.open_board("Antennas")
        self.app.stroke(board, [(10, 10), (200, 200)], 0, 2)
        self.view.show(None)
        self.fake.pump()
        # Delete... asks first; Cancel keeps it.
        self.fake.control(BOARDS, "boards", "AG7EW:1", what="pick")
        self.fake.pump()
        self.fake.control(BOARDS, "delete")
        self.fake.pump()
        self.assertIn("haven't sent is lost", self.fake.asks[0].params["text"])
        self.fake.cancel_ask()
        self.fake.pump()
        self.assertIn(board.key, self.app.boards)
        # The Delete key on the row, then OK: the board, its tab, its file
        # and what waited on it go.
        self.fake.control(BOARDS, "boards", "AG7EW:1", what="delete")
        self.fake.pump()
        self.fake.answer_ask()
        self.fake.pump()
        self.assertNotIn(board.key, self.app.boards)
        self.assertNotIn(tab, self.fake.tabs)
        self.assertEqual(self.view.boards, {})
        self.assertEqual(self.fake.find_control(BOARDS, "boards")["rows"], [])
        self.assertEqual(Store(self.dir).load_all(), [])
        self.assertEqual(self.app.pending, {})
        # Its number isn't used again.
        self.assertEqual(self.app.new_board("Next").number, 2)

    def test_a_right_click_on_a_row(self):
        board, _ = self.open_board("Antennas")
        self.view.show(None)
        self.fake.pump()
        self.fake.control(BOARDS, "boards", "AG7EW:1", what="menu")
        self.fake.pump()
        self.assertEqual([i.get("id") for i in self.fake.asks[0].params["items"]], ["open", None, "delete"])
        self.fake.pick("delete")
        self.fake.pump()
        self.assertEqual(self.fake.asks[0].params["title"], "Delete board")

    def test_a_ragtime_without_tabs(self):
        fake = FakeRagtime(call="AG7EW", app=3)
        plugin = Plugin(app=3, name="Telautograph", version="0.2")
        app = Telautograph(plugin, Store(self.dir), clock=Clock(fake))
        view = TabsView(plugin, app)
        app.views.append(view)
        fake.attach(plugin)
        fake.pump()
        plugin.has_tabs = False         # as an older Ragtime's hello says
        fake.raise_window()
        fake.pump()
        self.assertEqual(fake.tabs, {})


class InTabsBackground(unittest.TestCase):
    """The background picture, from the received folder, per board."""

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.fake = FakeRagtime(call="AG7EW", locator="CN85pm", app=3, seals=True)
        self.plugin = Plugin(app=3, name="Telautograph", version="0.2")
        self.app = Telautograph(self.plugin, Store(self.dir), clock=Clock(self.fake))
        self.view = TabsView(self.plugin, self.app)
        self.app.views.append(self.view)
        self.fake.attach(self.plugin)
        self.fake.pump()
        self.plugin.data_dir = self.dir
        self.images = os.path.join(self.dir, "received")
        os.makedirs(self.images)
        # The plugin reads the received folder as Ragtime shows it: this temp dir.
        self._default_folder = received.default_folder
        received.default_folder = lambda: self.images
        self.png = _png()
        with open(os.path.join(self.images, "logo.png"), "wb") as f:
            f.write(self.png)
        with open(os.path.join(self.images, "notes.txt"), "w") as f:
            f.write("not a picture")
        with open(os.path.join(self.images, "broken.png"), "wb") as f:
            f.write(b"not a png at all")

    def tearDown(self):
        received.default_folder = self._default_folder
        shutil.rmtree(self.dir)

    def open_board(self, title="Field Day"):
        board = self.app.new_board(title)
        self.view.show(board)
        self.fake.pump()
        tab = self.view._by_key[board.key]
        self.fake.paint(tab, "board", 1024, 768)        # as Ragtime shows it: 1 to 1
        return board, tab

    def kinds(self, ops):
        return [op[0] for op in ops]

    def _image_op(self, ops):
        for op in ops:
            if op[0] == "image":
                return op
        return None

    def test_the_board_menu_and_the_canvas(self):
        board, tab = self.open_board()
        self.assertIsNone(self._image_op(self.fake.paint(tab, "board", 1024, 768)))
        self.fake.pointer(tab, "down", 400, 400, button="right")
        self.fake.pump()
        popup = self.fake.asks[0]
        self.assertEqual(popup.kind, "popup")
        ids = [i.get("id") for i in popup.params["items"] if not i.get("separator")]
        self.assertEqual(ids, ["send", "lock", "place", "close", "bg-map", "bg-use", "bg-none"])
        self.fake.pick("bg-use")
        self.fake.pump()
        ask = self.fake.asks[0]
        self.assertEqual(ask.kind, "ask")
        field = next(f for f in ask.params.get("fields", []) if f.get("kind") == "choice")
        labels = [o.get("label", "") for o in field.get("options", [])]
        self.assertTrue(any("logo.png" in n for n in labels))
        self.assertFalse(any("notes.txt" in n for n in labels))
        self.assertFalse(any("broken.png" in n for n in labels))
        self.assertEqual(field.get("value"), "")
        self.fake.answer_ask({"name": "logo.png"})
        self.fake.pump()
        self.assertEqual(board.background, "logo.png")
        self.assertEqual(self.fake.images.get("bg-" + tab), self.png)
        self.assertEqual(Store(self.dir).load_all()[0].background, "logo.png")
        op = self._image_op(self.fake.paint(tab, "board", 1024, 768))
        self.assertIsNotNone(op)
        self.assertEqual(op[1], "bg-" + tab)
        # A re-open of the popup shows the tick.
        self.fake.pointer(tab, "down", 400, 400, button="right")
        self.fake.pump()
        items = self.fake.asks[0].params["items"]
        self.assertEqual(next(i for i in items if i.get("id") == "bg-none").get("checked"), False)
        self.fake.pick(None)                     # click away: the tick is a tick

    def test_clearing_the_background(self):
        board, tab = self.open_board()
        self.fake.pointer(tab, "down", 400, 400, button="right")
        self.fake.pump()
        self.fake.pick("bg-use")
        self.fake.pump()
        self.fake.answer_ask({"name": "logo.png"})
        self.fake.pump()
        self.assertEqual(board.background, "logo.png")
        self.fake.pointer(tab, "down", 400, 400, button="right")
        self.fake.pump()
        self.fake.pick("bg-none")
        self.fake.pump()
        self.assertEqual(board.background, "")
        self.assertIsNone(self._image_op(self.fake.paint(tab, "board", 1024, 768)))
        self.assertEqual(Store(self.dir).load_all()[0].background, "")

    def test_a_refusal_is_said_out_loud(self):
        board, tab = self.open_board()
        self.fake.pointer(tab, "down", 400, 400, button="right")
        self.fake.pump()
        self.fake.pick("bg-use")
        self.fake.pump()
        self.fake.answer_ask({"name": "logo.png"})
        self.fake.pump()
        self.assertEqual(board.background, "logo.png")

        real_request = self.plugin.request

        def refused(method, params=None, on_result=None, on_error=None, before_ready=False):
            if method == "tab.image" and on_error is not None:
                on_error(RpcError(-32602, "not a PNG"))
                return
            return real_request(method, params, on_result, on_error, before_ready)

        self.plugin.request = refused
        self.view.boards[tab].hand_over_image()
        self.fake.pump()
        asks = [a for a in self.fake.asks if a.kind == "ask"]
        self.assertEqual(len(asks), 1)
        self.assertIn("couldn't be used", asks[0].text)
        self.assertIn("not a PNG", asks[0].text)

    def _patch_map_fetch(self, fake_fetch):
        import telautograph.map as mapmod
        real = mapmod.fetch_board_map_png
        mapmod.fetch_board_map_png = fake_fetch
        return lambda: setattr(mapmod, "fetch_board_map_png", real)

    def _map_path(self, grid):
        import telautograph.map as mapmod
        return os.path.join(self.images, mapmod.map_name(grid))

    def test_the_map_my_location_form_and_the_map(self):
        board, tab = self.open_board()
        calls = []

        import telautograph.map as mapmod

        def fake_fetch(lat, lon, radius_km, grid, cache_dir, out_folder=None):
            calls.append((lat, lon, radius_km, grid))
            target = os.path.join(self.images, mapmod.map_name(grid))
            with open(target, "wb") as f:
                f.write(_png(8, 8, (30, 120, 40)))
            return target

        restore = self._patch_map_fetch(fake_fetch)
        try:
            self.fake.pointer(tab, "down", 400, 400, button="right")
            self.fake.pump()
            self.fake.pick("bg-map")
            self.fake.pump()
            ask = self.fake.asks[0]
            self.assertEqual(ask.kind, "ask")
            self.assertEqual(ask.title, "Map my location")
            fields = {f.get("kind"): f for f in ask.params.get("fields", [])}
            self.assertIn("choice", fields)
            labels = [o.get("label", "") for o in fields["choice"].get("options", [])]
            self.assertTrue(any("This station's grid" in n and "CN85pm" in n for n in labels))
            self.assertTrue(any("Type a grid" in n for n in labels))
            self.assertEqual(fields["choice"].get("value"), "CN85pm")
            self.fake.answer_ask({"grid": "CN85pm"})
            self.fake.pump()
            # The confirmation popup names the file and the folder; then answer it.
            ask = self.fake.asks[-1]
            self.assertEqual(ask.title, "Map my location")
            self.assertIn("Ragtime received", ask.text)
            self.assertIn("telautograph_map_CN85PM.png", ask.text)
            self.fake.answer_ask()
            self.fake.pump()
            # The map is made on a worker thread: wait for it, then for the plugin.
            self.view.boards[tab]._map_thread.join(timeout=10)
            self.fake.pump()
            expected = os.path.basename(self._map_path("CN85pm"))
            self.assertEqual(board.background, expected)
            self.assertTrue(os.path.exists(self._map_path("CN85pm")))
            self.assertEqual(Store(self.dir).load_all()[0].background, expected)
            self.assertEqual(len(calls), 1)
            self.assertEqual(calls[0][3], "CN85pm")
            self.assertEqual(calls[0][2], 15.0)
            lat, lon, _, _ = calls[0]
            self.assertAlmostEqual(lat, 45.520833, places=4)
            self.assertAlmostEqual(lon, -122.708333, places=4)
            # The canvas shows the map.
            op = self._image_op(self.fake.paint(tab, "board", 1024, 768))
            self.assertIsNotNone(op)
            self.assertEqual(op[1], "bg-" + tab)
        finally:
            restore()

    def test_the_map_my_location_typed_locator(self):
        board, tab = self.open_board()
        calls = []

        import telautograph.map as mapmod

        def fake_fetch(lat, lon, radius_km, grid, cache_dir, out_folder=None):
            calls.append((lat, lon, radius_km, grid))
            target = os.path.join(self.images, mapmod.map_name(grid))
            with open(target, "wb") as f:
                f.write(_png(8, 8, (30, 120, 40)))
            return target

        restore = self._patch_map_fetch(fake_fetch)
        try:
            self.fake.pointer(tab, "down", 400, 400, button="right")
            self.fake.pump()
            self.fake.pick("bg-map")
            self.fake.pump()
            self.fake.answer_ask({"grid": "type", "locator": "CN85"})
            self.fake.pump()
            ask = self.fake.asks[-1]
            self.assertIn("telautograph_map_CN85.png", ask.text)
            self.fake.answer_ask()
            self.fake.pump()
            self.view.boards[tab]._map_thread.join(timeout=10)
            self.fake.pump()
            expected = os.path.basename(self._map_path("CN85"))
            self.assertEqual(board.background, expected)
            self.assertEqual(calls[0][3], "CN85")
            lat, lon, _, _ = calls[0]
            self.assertAlmostEqual(lat, 45.5, places=4)
            self.assertAlmostEqual(lon, -123.0, places=4)
        finally:
            restore()

    def test_the_map_my_location_bad_locator_asks_again(self):
        board, tab = self.open_board()
        restore = self._patch_map_fetch(lambda *a, **kw: None)
        try:
            self.fake.pointer(tab, "down", 400, 400, button="right")
            self.fake.pump()
            self.fake.pick("bg-map")
            self.fake.pump()
            self.fake.answer_ask({"grid": "type", "locator": "ZZ99"})
            self.fake.pump()
            # The operator is asked again with the same form.
            ask = self.fake.asks[0]
            self.assertEqual(ask.title, "Map my location")
            self.assertEqual(ask.kind, "ask")
            self.assertTrue(any("4 or 6 characters" in (a.text or "") for a in self.fake.asks))
        finally:
            restore()

    def test_a_map_that_fails_is_said_out_loud(self):
        board, tab = self.open_board()

        def failing(lat, lon, radius_km, grid, cache_dir, out_folder=None):
            raise RuntimeError("no map tiles could be fetched or decoded")

        restore = self._patch_map_fetch(failing)
        try:
            self.fake.pointer(tab, "down", 400, 400, button="right")
            self.fake.pump()
            self.fake.pick("bg-map")
            self.fake.pump()
            self.fake.answer_ask({"grid": "type", "locator": "CN85pm"})
            self.fake.pump()
            self.fake.answer_ask()
            self.fake.pump()
            self.view.boards[tab]._map_thread.join(timeout=10)
            self.fake.pump()
            asks = [a for a in self.fake.asks if a.kind == "ask"]
            self.assertTrue(any("couldn't be made" in a.text for a in asks),
                            "no map failure was said: %s" % [a.text for a in asks])
            self.assertEqual(board.background, "")
        finally:
            restore()

    def test_the_map_my_location_no_station_locator(self):
        self.plugin.locator = ""
        board, tab = self.open_board()
        calls = []

        import telautograph.map as mapmod

        def fake_fetch(lat, lon, radius_km, grid, cache_dir, out_folder=None):
            calls.append((lat, lon, radius_km, grid))
            target = os.path.join(self.images, mapmod.map_name(grid))
            with open(target, "wb") as f:
                f.write(_png(8, 8, (30, 120, 40)))
            return target

        restore = self._patch_map_fetch(fake_fetch)
        try:
            self.fake.pointer(tab, "down", 400, 400, button="right")
            self.fake.pump()
            self.fake.pick("bg-map")
            self.fake.pump()
            ask = self.fake.asks[0]
            fields = {f.get("kind"): f for f in ask.params.get("fields", [])}
            labels = [o.get("label", "") for o in fields["choice"].get("options", [])]
            self.assertEqual(labels, ["Type a grid"])
            self.assertEqual(fields["choice"].get("value"), "type")
            self.fake.answer_ask({"grid": "type", "locator": "CN85pm"})
            self.fake.pump()
            ask = self.fake.asks[-1]
            self.assertIn("telautograph_map_CN85PM.png", ask.text)
            self.fake.answer_ask()
            self.fake.pump()
            self.view.boards[tab]._map_thread.join(timeout=10)
            self.fake.pump()
            self.assertEqual(board.background, os.path.basename(self._map_path("CN85pm")))
            self.assertEqual(len(calls), 1)
        finally:
            restore()

class OtherRecords(unittest.TestCase):
    def test_they_come_back(self):
        i = Invite("AG7EW", 3, "Field Day antenna")
        self.assertEqual(coding.decode_any(coding.encode_invite(i)), i)
        h = Have("AG7EW", 3, {"AG7EW": (12, {1, 2, 5, 12}), "K7ABC/P": (1, {1}), "W1AW": (9, {9})})
        self.assertEqual(coding.decode_any(coding.encode_have(h)), h)
        batch = coding.encode_batch(B(1, OPEN))
        c = Copies([("K7ABC", 1795905000, batch), ("AG7EW", 1795905123, batch)])
        self.assertEqual(coding.decode_any(coding.encode_copies(c)), c)
        self.assertEqual(coding.decode_any(batch), B(1, OPEN))
        self.assertIsNone(coding.decode_any(b"\x09\x01"))
        self.assertIsNone(coding.decode_any(coding.encode_copies(c)[:-3]))

    def test_the_bytes(self):
        # As README.md, "The bytes", spells them out (and the bench's bot
        # makes them, tests/TelautographBot.h).
        self.assertEqual(coding.encode_invite(Invite("AG7EW", 3, "73")).hex(), "02077a22d80003" + "02" +
                         hamtext.encode("73").hex())
        self.assertEqual(coding.encode_have(Have("AG7EW", 3, {"AG7EW": (10, {1, 2, 3, 9, 10})})).hex(),
                         "03077a22d8000301" + "077a22d8000a" + "e080")
        self.assertEqual(coding.encode_copies(Copies([("W1AW", 0x6b0c7a28, b"\x01\x02")])).hex(),
                         "0401" + pack_call("W1AW").hex() + "6b0c7a28" + "02" + "0102")
        # A request is a summary with type 5.
        r = Request("AG7EW", 3, {"AG7EW": (10, {1, 2, 3, 9, 10})})
        self.assertEqual(coding.encode_have(r).hex(), "05077a22d8000301" + "077a22d8000a" + "e080")
        self.assertEqual(coding.decode_any(coding.encode_have(r)), r)
        self.assertNotEqual(coding.decode_any(coding.encode_have(r)), Have("AG7EW", 3, r.authors))

    def test_a_request_too_big_leaves_out_the_least_held(self):
        authors = {"K%dABC" % i: (600, set(range(1, 601))) for i in range(3)}
        authors["W1AW"] = (2, {2})
        data = coding.encode_request(Request("AG7EW", 1, authors), 225)
        self.assertLessEqual(len(data), 225)
        back = coding.decode_any(data)
        self.assertIsInstance(back, Request)
        self.assertNotIn("W1AW", back.authors)      # the fewest held went first
        self.assertEqual(len(back.authors), 2)

    def test_the_bench_bots_bytes(self):
        # Made by the bench's bot (tests/TelautographBot.h), checked there
        # too (tests/TelautographBotTest.cpp).
        face = bytes.fromhex(
            "0194218fc00002000381028fa94c7c392eee63b52e062c450963e53c53a438336236136f36e38d3ac3cb3eb22b24b26c28d2ae"
            "2af2a12a22832642452250c807c9201901072403111ec4d952950d575558c2be2f812199dd61187de8ae5340")
        b = coding.decode(face)
        self.assertEqual((b.owner, b.board, b.batch), ("W1AW", 2, 3))
        self.assertEqual([e.kind for e in b.entries], [coding.OPEN] + [coding.STROKE] * 4 + [coding.TEXT])
        self.assertEqual(b.entries[0].text, "W1AW's doodles")
        self.assertEqual(b.entries[1].points[0], (552, 300))
        self.assertEqual(b.entries[-1].text, "Draw here, anyone")
        self.assertEqual(coding.encode_batch(b), face)
        tick = Batch("AG7EW", 1, 2, [Entry(coding.STROKE, colour=3, width=1, points=[(120, 690), (128, 700), (146, 674)])])
        self.assertEqual(coding.encode_batch(tick).hex(), "01077a22d80001000216843c564a1512cc")
        self.assertEqual(coding.encode_have(Have("W1AW", 2, {"AG7EW": (2, {2}), "W1AW": (3, {3})})).hex(),
                         "0394218fc0000202077a22d800020094218fc0000300")
        c = coding.decode_any(bytes.fromhex("040194218fc06b0b55e85f") + face)
        self.assertEqual(c.copies, [("W1AW", 1795905000, face)])
        # The tally of a board holding W1AW's batch 3 and AG7EW's 2.
        board = Board("W1AW", 2)
        board.add("W1AW", 1795905000, b)
        board.add("AG7EW", 1795905009, Batch("W1AW", 2, 2, tick.entries))
        self.assertEqual("%04X" % board.stamp(), "472B")
        tally = coding.encode_tally(Tally("W1AW", 2, board.stamp(), board.tops()))
        self.assertEqual(tally.hex(), "0694218fc00002472b02077a22d8000294218fc00003")

    def test_a_long_title_is_cut(self):
        i = coding.decode_any(coding.encode_invite(Invite("AG7EW", 1, "x" * 200)))
        self.assertTrue(i.title and set(i.title) == {"x"} and len(hamtext.encode(i.title)) <= 64)

    def test_what_one_lacks(self):
        b = board_with(("AG7EW", 100, B(1, OPEN)), ("AG7EW", 110, B(2, stroke(3))), ("K7ABC", 105, B(1, stroke(5))))
        have = b.have()
        self.assertEqual(have.authors, {"AG7EW": (2, {1, 2}), "K7ABC": (1, {1})})
        self.assertEqual(b.lacking(have), [])
        lacks = b.lacking(Have("AG7EW", 1, {"AG7EW": (2, {2})}))
        self.assertEqual([(a, n, t) for a, n, t, _ in lacks], [("AG7EW", 1, 100), ("K7ABC", 1, 105)])
        self.assertEqual(lacks[0][3], coding.encode_batch(B(1, OPEN)))


class Station:
    """One station: a FakeRagtime, the plugin and Telautograph."""

    def __init__(self, call, folder, seals=True):
        self.fake = FakeRagtime(call=call, app=3, seals=seals)
        self.plugin = Plugin(app=3, name="Telautograph", version="0.1")
        self.app = Telautograph(self.plugin, Store(folder), clock=Clock(self.fake))
        self.view = View()
        self.app.views.append(self.view)
        self.fake.attach(self.plugin)

    def board(self, key):
        return self.app.boards.get(key)


def order(board):
    return [(a, t, b.batch) for a, t, b in board.batches()]


class OnTheAir(unittest.TestCase):
    def setUp(self):
        self.dirs = [tempfile.mkdtemp(), tempfile.mkdtemp()]
        self.a = Station("AG7EW", self.dirs[0])
        self.b = Station("K7ABC", self.dirs[1])
        pair(self.a.fake, self.b.fake)
        pump(self.a.fake)

    def tearDown(self):
        for d in self.dirs:
            shutil.rmtree(d)

    def test_a_board_on_d2g(self):
        a, b = self.a, self.b
        board = a.app.new_board("Net map", show_to="K7ABC")
        pump(a.fake)
        # The Open went, and an invitation K7ABC sees in its Broadcast tab.
        sent = [(s.path, s.to, s.notice) for s in a.fake.sent]
        self.assertEqual(sent, [("broadcast", None, None), ("broadcast", "K7ABC", "shows K7ABC the board \u201cNet map\u201d")])
        theirs = b.board(board.key)
        self.assertEqual(theirs.title, "Net map")
        self.assertEqual(theirs.home, "net")
        self.assertEqual(b.fake.notes[0][0], "broadcast")
        self.assertIn("Boards from AG7EW", b.fake.notes[0][1])
        self.assertEqual(b.fake.menu_for["AG7EW"][0]["items"], [{"id": "open:AG7EW:1", "label": "Net map"}])
        self.assertEqual(b.fake.menu[1]["items"], [{"id": "open:AG7EW:1", "label": "Net map"}])
        self.assertNotIn("AG7EW", a.fake.menu_for)

        # Each draws; each hears the other's, and both show the same board.
        a.app.stroke(board, [(10, 10), (200, 40), (300, 300)], 1, 1)
        advance(QUIET_S / 2, a.fake)
        b.app.stroke(theirs, [(500, 500), (700, 600)], 2, 2)
        advance(QUIET_S + 1, a.fake)
        self.assertEqual(order(board), order(theirs))
        self.assertEqual(len(board.live()), 2)
        self.assertEqual(board.authors(), ["AG7EW", "K7ABC"])
        self.assertEqual(board.unsent, set())
        self.assertEqual(theirs.unsent, set())

        # Kept on both sides, with the times every station orders it by.
        self.assertEqual(order(Store(self.dirs[0]).load_all()[0]), order(board))
        self.assertEqual(order(Store(self.dirs[1]).load_all()[0]), order(theirs))

    def test_a_deleted_board_stays_deleted(self):
        a, b = self.a, self.b
        board = a.app.new_board("Net map")
        a.app.stroke(board, [(10, 10), (200, 200)], 0, 1)
        a.app.send_now(board)
        pump(a.fake)
        self.assertIsNotNone(b.board(board.key))
        b.app.delete(b.board(board.key))
        self.assertEqual(b.view.deleted, [board.key])
        # More marks on it: let go, here and after a restart.
        a.app.stroke(board, [(50, 50), (300, 90)], 1, 1)
        a.app.send_now(board)
        pump(a.fake)
        self.assertIsNone(b.board(board.key))
        self.assertEqual(Store(self.dirs[1]).load_all(), [])
        self.assertIn(board.key, Store(self.dirs[1]).deleted)
        # Shown to it again: welcome.
        a.app.show_to(board, "K7ABC")
        pump(a.fake)
        self.assertIsNotNone(b.board(board.key))

    def test_ours_take_the_time_their_record_went_with(self):
        a, b = self.a, self.b
        board = a.app.new_board("Late")
        a.fake.hold("away", "broadcast")
        a.app.stroke(board, [(10, 10), (20, 20)], 0, 0)
        a.app.send_now(board)
        made_here = order(board)[-1][1]
        advance(30, a.fake)
        self.assertIn(("AG7EW", 2), board.unsent)
        self.assertTrue(any(why == "queued" or why == "held" for _, why in a.app.going(board)))
        a.fake.release("broadcast")
        pump(a.fake)
        self.assertEqual(board.unsent, set())
        self.assertGreater(order(board)[-1][1], made_here)
        self.assertEqual(order(board), order(b.board(board.key)))
        self.assertEqual(Store(self.dirs[0]).load_all()[0].unsent, set())

    def test_what_never_went_goes_next_time(self):
        a = self.a
        board = a.app.new_board("Unsent")
        pump(a.fake)
        a.fake.set_host(False)
        a.app.stroke(board, [(10, 10), (20, 20)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        self.assertIn(("AG7EW", 2), board.unsent)
        again = Station("AG7EW", self.dirs[0])
        kept = again.board(board.key)
        self.assertEqual(kept.unsent, {("AG7EW", 2)})
        pump(again.fake)
        self.assertEqual([coding.decode(s.data).batch for s in again.fake.sent], [2])
        self.assertEqual(kept.unsent, set())

    def test_a_ragchew_board(self):
        a, b = self.a, self.b
        board = a.app.new_board("Just us", home="ragchew", show_to="K7ABC")
        pump(a.fake)
        # No ragchew yet: Ragtime is asked to call, and nothing goes.
        self.assertEqual(a.fake.call_requests, [("K7ABC", "to show the board \u201cJust us\u201d")])
        self.assertEqual(a.fake.sent, [])
        a.app.stroke(board, [(10, 10), (20, 400)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        self.assertEqual(a.fake.sent, [])

        # The ragchew starts: the invitation and our summary go, K7ABC's
        # summary comes back, and what it lacks follows.
        start_session(a.fake, b.fake)
        pump(a.fake)
        theirs = b.board(board.key)
        self.assertIsNotNone(theirs)
        self.assertEqual(theirs.home, "ragchew")
        self.assertEqual(order(theirs), order(board))
        self.assertEqual(theirs.title, "Just us")
        self.assertEqual(board.unsent, set())
        self.assertTrue(all(s.path == "session" for s in a.fake.sent + b.fake.sent))
        self.assertEqual(b.fake.notes[0][0], "session")
        self.assertIn("in the ragchew with K7ABC", a.app.where(board))

        # Live: a shorter pause.
        b.app.stroke(theirs, [(600, 600), (700, 700)], 3, 1)
        advance(QUIET_SESSION_S + 0.5, a.fake)
        self.assertEqual(order(board), order(theirs))
        self.assertEqual(len(board.live()), 2)

        # The ragchew ends: the board stays, and what is drawn waits.
        a.fake.end_session()
        b.fake.end_session()
        pump(a.fake)
        a.app.stroke(board, [(5, 5), (9, 9)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        self.assertEqual(len(board.unsent), 1)
        self.assertEqual(len(board.batches()), len(theirs.batches()) + 1)

    def test_catching_up_in_a_ragchew(self):
        a, b = self.a, self.b
        # Each heard part of a net board: the Open and W1AW's, and NA6Q's.
        t = 1795900000
        board = a.app.board("W1AW", 2)
        a.app._take(board, [("W1AW", t, Batch("W1AW", 2, 1, [OPEN]), None)])
        theirs = b.app.board("W1AW", 2)
        b.app._take(theirs, [("NA6Q", t + 5, Batch("W1AW", 2, 1, [stroke(4)]), None),
                             ("W1AW", t + 9, Batch("W1AW", 2, 2, [stroke(3)]), None)])
        start_session(a.fake, b.fake)
        pump(a.fake)
        a.app.show_to(board, "K7ABC")
        pump(a.fake)
        self.assertEqual(order(board), order(theirs))
        self.assertEqual(order(board), [("W1AW", t, 1), ("NA6Q", t + 5, 1), ("W1AW", t + 9, 2)])
        self.assertEqual(board.title, "Antennas")
        # A copy says who drew it and when, not who passed it on.
        copies = [coding.decode_any(s.data) for s in b.fake.sent if s.data[0] == coding.COPIES]
        self.assertEqual([(au, tm) for c in copies for au, tm, _ in c.copies], [("NA6Q", t + 5), ("W1AW", t + 9)])
        # Drawn on in the ragchew: in the stream, and on D2G for the net.
        a.app.stroke(board, [(1, 1), (2, 300)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        self.assertEqual(order(board), order(theirs))
        last = [s.path for s in a.fake.sent][-2:]
        self.assertEqual(last, ["broadcast", "session"])

    def test_heard_strokes_are_drawn_out(self):
        a, b = self.a, self.b
        board = a.app.new_board("Pen")
        pump(a.fake)
        theirs = b.board(board.key)
        a.app.stroke(board, [(0, 0), (400, 0)], 0, 0)
        a.app.stroke(board, [(0, 100), (400, 100)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        out = b.app.drawing_out(theirs)
        self.assertEqual(sorted(out.values()), [0.0, 0.0])
        b.fake.clock.now += 0.5
        out = b.app.drawing_out(theirs)
        self.assertEqual(sorted(round(v, 2) for v in out.values()), [0.0, 0.5])
        b.fake.clock.now += 2
        self.assertEqual(b.app.drawing_out(theirs), {})
        self.assertEqual(a.app.drawing_out(board), {})      # ours aren't

    def test_a_sealed_board(self):
        a, b = self.a, self.b
        board = a.app.new_board("Field Day", sealed=True)
        pump(a.fake)
        self.assertTrue(board.sealed)
        self.assertTrue(all(s.sealed for s in a.fake.sent))
        self.assertIn("sealed", a.app.where(board))
        # A stroke K7ABC misses: mended at the seal, a minute on.
        a.fake.lose_next()
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        pump(a.fake)
        theirs = b.board(board.key)
        self.assertEqual(theirs.heard_of("AG7EW"), (1, 1))
        self.assertEqual(a.app.seal_words(board), "2 of yours waiting for their seal")
        advance(a.fake.SEAL_AFTER_S + 1, a.fake)
        self.assertEqual(a.app.seal_words(board), "yours sealed")
        self.assertEqual(order(theirs), order(board))
        self.assertEqual(len(theirs.live()), 1)
        # What K7ABC draws on it goes sealed too.
        b.app.stroke(theirs, [(300, 300), (310, 320)], 0, 0)
        b.app.send_now(theirs)
        pump(b.fake)
        self.assertTrue(b.fake.sent[-1].sealed)

    def test_sealed_with_its_open_lost(self):
        a, b = self.a, self.b
        a.fake.lose_next()
        board = a.app.new_board("Lost open", sealed=True)
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (20, 20)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        # Before the seal mends the Open, a sealed batch says what it is.
        theirs = b.board(board.key)
        self.assertFalse(theirs.opened)
        self.assertTrue(theirs.sealed)
        self.assertTrue(Store(self.dirs[1]).load_all()[0].sealed)
        advance(a.fake.SEAL_AFTER_S + 1, a.fake)
        self.assertTrue(theirs.opened)

    def test_no_seals_from_ragtime(self):
        a = self.a
        a.fake.set_seals(False)
        pump(a.fake)
        board = a.app.new_board("Plain", sealed=True)
        pump(a.fake)
        self.assertFalse(a.fake.sent[-1].sealed)
        self.assertIn("unsealed", a.app.where(board))
        # Turned off after it was asked: sent again unsealed.
        a.fake.set_seals(True)
        pump(a.fake)
        a.fake.seals = False
        a.app.stroke(board, [(10, 10), (20, 20)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        self.assertEqual(board.unsent, set())
        self.assertFalse(a.fake.sent[-1].sealed)


    def test_a_late_joiner_asks_for_the_board(self):
        a, b = self.a, self.b
        a.fake.set_gear(1.0)        # so slow AG7EW's operator is asked
        # K7ABC misses the Open and the first stroke.
        a.fake.lose_next(2)
        board = a.app.new_board("Late net")
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        pump(a.fake)
        a.app.stroke(board, [(300, 300), (310, 330)], 1, 1)
        a.app.send_now(board)
        pump(a.fake)
        theirs = b.board(board.key)
        self.assertFalse(theirs.opened)
        self.assertTrue(b.app.missing(theirs))
        self.assertEqual(b.app.request_words(theirs), "asking AG7EW for it shortly")
        ask = b.fake.menu_for["AG7EW"][1]
        self.assertEqual(ask["items"], [{"id": "ask:AG7EW:1", "label": theirs.title}])

        # Asked from AG7EW's menu: a Request to AG7EW, with a notice.
        b.fake.invoke_menu("ask:AG7EW:1", "AG7EW")
        pump(b.fake)
        sent = b.fake.sent[-1]
        self.assertEqual((sent.path, sent.to, sent.notice), ("broadcast", "AG7EW", "asks AG7EW for board AG7EW/1"))
        self.assertIsInstance(coding.decode_any(sent.data), Request)
        self.assertEqual(b.app.request(theirs), "wait")
        self.assertEqual(b.app.request_words(theirs), "asked AG7EW for it")

        # AG7EW's operator is asked, and says yes: what K7ABC lacks goes
        # again as copies, and both show the same board.
        self.assertEqual(a.view.requests, [(board.key, "K7ABC")])

        # Telautograph's name clicked on that notice line, at either end:
        # the board it is about, in its tab.
        a.fake.open_notice(sent.data, "K7ABC", notice=sent.notice, to="AG7EW")
        pump(a.fake)
        self.assertIs(a.view.shown[-1], board)
        b.fake.open_notice(sent.data, "K7ABC", notice=sent.notice, to="AG7EW", ours=True)
        pump(b.fake)
        self.assertIs(b.view.shown[-1], theirs)
        # A record about a board not here, or none we read: the Boards list.
        b.fake.open_notice(coding.encode_invite(coding.Invite("W1AW", 9, "Elsewhere")), "W1AW")
        pump(b.fake)
        self.assertIsNone(b.view.shown[-1])
        b.fake.open_notice(b"\xff\x00", "W1AW")
        pump(b.fake)
        self.assertIsNone(b.view.shown[-1])
        self.assertEqual([(c, n) for c, n, _ in a.app.asks(board)], [("K7ABC", 2)])
        self.assertIn("K7ABC asks for it", a.app.request_words(board))
        self.assertEqual(a.app.answer_request(board, "K7ABC"), 2)
        pump(a.fake)
        copies, tally = a.fake.sent[-2:]
        self.assertEqual(coding.decode_any(tally.data), a.app.tally_of(board))
        self.assertEqual((copies.path, copies.to, copies.notice, copies.sealed),
                         ("broadcast", "K7ABC", "sends K7ABC the board \u201cLate net\u201d", False))
        self.assertIsInstance(coding.decode_any(copies.data), Copies)
        self.assertTrue(theirs.opened)
        self.assertEqual(order(theirs), order(board))
        self.assertFalse(b.app.missing(theirs))
        self.assertEqual(a.app.asks(board), [])
        self.assertEqual(a.app.request_words(board), "")

        # Asked again after the wait, holding it all: nothing to answer.
        advance(REQUEST_GAP_S + 1, b.fake)
        self.assertEqual(b.app.request(theirs), "broadcast")
        pump(b.fake)
        self.assertEqual(a.view.requests, [(board.key, "K7ABC")])
        self.assertEqual(a.app.asks(board), [])

    def test_a_request_for_a_sealed_board(self):
        a, b = self.a, self.b
        a.fake.lose_next()
        board = a.app.new_board("Sealed net", sealed=True)
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (20, 20)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        theirs = b.board(board.key)
        b.app.request(theirs)
        pump(b.fake)
        # Sent before the seal mends it: sealed copies, as the board's
        # batches go.
        self.assertEqual(a.app.answer_request(board, "K7ABC"), 1)
        pump(a.fake)
        self.assertTrue(a.fake.sent[-1].sealed)
        self.assertTrue(theirs.opened)

    def test_not_now(self):
        a, b = self.a, self.b
        a.fake.set_gear(1.0)
        a.fake.lose_next()
        board = a.app.new_board("Busy net")
        pump(a.fake)
        theirs = b.board(board.key) or b.app.board("AG7EW", board.number)
        b.app.request(theirs)
        pump(b.fake)
        n = len(a.fake.sent)
        self.assertEqual(a.app.answer_request(board, "K7ABC", send=False), 0)
        self.assertEqual(len(a.fake.sent), n)
        self.assertEqual(a.app.asks(board), [])
        self.assertFalse(theirs.opened)

    def test_a_ragchew_request_is_the_catch_up(self):
        a, b = self.a, self.b
        a.fake.lose_next()
        board = a.app.new_board("Chew")
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (20, 20)], 0, 0)
        a.app.send_now(board)
        pump(a.fake)
        theirs = b.board(board.key)
        start_session(b.fake, a.fake)
        pump(b.fake)
        self.assertEqual(b.app.request(theirs), "session")
        advance(1, b.fake)
        # No prompt: the summary in the ragchew brings what K7ABC lacks.
        self.assertEqual(a.view.requests, [])
        self.assertTrue(theirs.opened)
        self.assertEqual(order(theirs), order(board))

    def test_batches_on_d2g_fit_a_copy(self):
        a = self.a
        board = a.app.new_board("Full")
        pump(a.fake)
        for i in range(40):
            a.app.stroke(board, [(10 + i * 20, 10 + (j * 37) % 700) for j in range(30)], i % 8, 1)
        batches = a.app.send_now(board)
        room = a.app.room()
        for b in batches:
            data = coding.encode_batch(b)
            self.assertLessEqual(coding.copy_bytes("AG7EW", data) + 2, room)
        self.assertTrue(any(coding.copy_bytes("AG7EW", coding.encode_batch(b)) + 2 > room - 12 for b in batches))


def kinds(sent, kind):
    return [x for x in sent if isinstance(coding.decode_any(x.data), kind)]


class Tallies(unittest.TestCase):
    """A board gone quiet is tallied, so a station that lost its last
    batches knows, and catches up by itself."""

    def setUp(self):
        self.dirs = [tempfile.mkdtemp(), tempfile.mkdtemp()]
        self.a = Station("AG7EW", self.dirs[0])
        self.b = Station("K7ABC", self.dirs[1])
        pair(self.a.fake, self.b.fake)
        pump(self.a.fake)

    def tearDown(self):
        for d in self.dirs:
            shutil.rmtree(d)

    def test_tally_bytes(self):
        t = Tally("AG7EW", 3, 0x3F2A, {"AG7EW": 4, "K7ABC": 2})
        data = coding.encode_tally(t)
        self.assertEqual(data[0], coding.TALLY)
        self.assertEqual(len(data), 1 + 4 + 2 + 2 + 1 + 2 * (4 + 2))
        self.assertEqual(coding.decode_any(data), t)
        # Too long for the room: the authors with the fewest batches go,
        # the owner last.
        many = Tally("AG7EW", 3, 1, {"AG7EW": 1, "K7ABC": 9, "W1AW": 5})
        cut = coding.decode_any(coding.encode_tally(many, room=10 + 2 * 6))
        self.assertEqual(cut.tops, {"AG7EW": 1, "K7ABC": 9})

    def test_the_stamp(self):
        one = board_with(("AG7EW", 100, B(1, OPEN)), ("K7ABC", 105, B(1, stroke(5))))
        two = board_with(("K7ABC", 105, B(1, stroke(5))), ("AG7EW", 100, B(1, OPEN)))
        self.assertEqual(one.stamp(), two.stamp())
        self.assertNotEqual(one.stamp(), 0)
        self.assertEqual(one.tops(), {"AG7EW": 1, "K7ABC": 1})
        one.add("AG7EW", 110, B(2, stroke(3)))
        self.assertNotEqual(one.stamp(), two.stamp())
        self.assertEqual(one.stamp(leave_out={("AG7EW", 2)}), two.stamp())
        self.assertEqual(Board("AG7EW", 1).stamp(), 0)

    def test_a_lost_last_batch_is_caught_up(self):
        a, b = self.a, self.b
        board = a.app.new_board("Tally net")
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        pump(a.fake)
        theirs = b.board(board.key)
        # K7ABC loses AG7EW's last stroke, and can't tell.
        a.fake.lose_next()
        a.app.stroke(board, [(300, 300), (310, 330)], 1, 1)
        a.app.send_now(board)
        pump(a.fake)
        self.assertFalse(b.app.missing(theirs))
        self.assertEqual(b.app.freshness(theirs)[0], "unconfirmed")
        n = len(a.fake.sent)

        # A minute quiet: AG7EW's tally waits to ride along with a burst...
        advance(TALLY_QUIET_S + 1, a.fake)
        tallies = kinds(a.fake.sent[n:], Tally)
        self.assertEqual(len(tallies), 1)
        self.assertEqual(tallies[0].state, "queued")
        self.assertEqual(coding.decode_any(tallies[0].data), a.app.tally_of(board))
        # ...and goes in the operator's next chat line's.
        a.fake.chat_line()
        pump(a.fake)
        self.assertEqual(tallies[0].state, "transmitted")
        self.assertEqual(a.app.freshness(board)[:3], ("fresh", 0, "AG7EW"))

        # K7ABC learns what it lacks, and asks AG7EW for it by itself, once.
        self.assertTrue(b.app.missing(theirs))
        self.assertEqual(b.app.freshness(theirs)[:2], ("missing", 1))
        self.assertEqual(b.app.request_words(theirs), "asking AG7EW for it shortly")
        m = len(b.fake.sent)
        advance(30, a.fake)
        asks = kinds(b.fake.sent[m:], Request)
        self.assertEqual([(x.to, x.notice) for x in asks], [("AG7EW", "asks AG7EW for the board \u201cTally net\u201d")])

        # AG7EW answers by itself, so little it is, with a tally riding
        # along; both boards are the same, and K7ABC is up to date.
        self.assertEqual(a.view.requests, [])
        self.assertEqual(order(theirs), order(board))
        self.assertEqual(b.app.freshness(theirs)[:3], ("fresh", 0, "AG7EW"))
        self.assertEqual(theirs.stamp(), board.stamp())
        # Quiet again: nothing more goes.
        n, m = len(a.fake.sent), len(b.fake.sent)
        advance(REQUEST_GAP_S + TALLY_QUIET_S + TALLY_RIDE_S + 10, a.fake)
        self.assertEqual(kinds(b.fake.sent[m:], Request), [])
        self.assertEqual(len(a.fake.sent), n)

    def test_one_tally_for_a_quiet_spell(self):
        a, b = self.a, self.b
        board = a.app.new_board("Two drawing")
        pump(a.fake)
        theirs = b.board(board.key)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        pump(a.fake)
        b.app.stroke(theirs, [(500, 500), (520, 540)], 0, 0)
        b.app.send_now(theirs)
        pump(a.fake)
        # K7ABC drew last, so K7ABC tallies; AG7EW's tally is let go.
        advance(TALLY_QUIET_S + TALLY_RIDE_S + 2, a.fake)
        self.assertEqual(kinds(a.fake.sent, Tally), [])
        self.assertEqual(len(kinds(b.fake.sent, Tally)), 1)
        for app, bd in ((a.app, board), (b.app, theirs)):
            self.assertEqual(app.freshness(bd)[:3], ("fresh", 0, "K7ABC"))

    def test_a_tally_behind_ours_is_answered(self):
        a, b = self.a, self.b
        board = a.app.new_board("Behind")
        pump(a.fake)
        theirs = b.board(board.key)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        pump(a.fake)
        # K7ABC tallies a board it lost AG7EW's stroke on.
        theirs_tally = coding.Tally("AG7EW", board.number, 0, {"AG7EW": 1})
        a.fake.hear(coding.encode_tally(theirs_tally), "K7ABC")
        pump(a.fake)
        n = len(a.fake.sent)
        advance(30, a.fake)
        answers = kinds(a.fake.sent[n:], Tally)
        self.assertEqual(len(answers), 1)
        self.assertEqual(coding.decode_any(answers[0].data).tops, {"AG7EW": 2})
        # A second one within two minutes isn't answered again.
        a.fake.hear(coding.encode_tally(theirs_tally), "K7ABC")
        n = len(a.fake.sent)
        advance(30, a.fake)
        self.assertEqual(kinds(a.fake.sent[n:], Tally), [])

    def test_another_asks_first(self):
        a, b = self.a, self.b
        board = a.app.new_board("Shared ask")
        pump(a.fake)
        theirs = b.board(board.key)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.fake.lose_next()
        a.app.send_now(board)
        pump(a.fake)
        a.fake.chat_line()
        advance(TALLY_QUIET_S + 1, a.fake)
        a.fake.chat_line()
        pump(a.fake)
        self.assertTrue(b.app.missing(theirs))
        # W1AW asks first: K7ABC holds back, for AG7EW's copies may do.
        b.fake.hear(coding.encode_request(Request("AG7EW", board.number, {}), 200), "W1AW", to="AG7EW")
        m = len(b.fake.sent)
        advance(60, b.fake)
        self.assertEqual(kinds(b.fake.sent[m:], Request), [])
        # They didn't come: K7ABC asks, after the wait.
        advance(REQUEST_GAP_S, b.fake)
        self.assertEqual(len(kinds(b.fake.sent[m:], Request)), 1)

    def test_a_slow_gear_asks_the_operator(self):
        a, b = self.a, self.b
        a.fake.set_gear(1.0)
        board = a.app.new_board("Slow")
        pump(a.fake)
        a.fake.lose_next()
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        advance(TALLY_QUIET_S + TALLY_RIDE_S + 30, a.fake)
        theirs = b.board(board.key)
        self.assertEqual(a.view.requests, [(board.key, "K7ABC")])
        self.assertTrue(b.app.missing(theirs))

    def test_a_ragchew_board_is_tallied_in_the_ragchew(self):
        a, b = self.a, self.b
        start_session(a.fake, b.fake)
        pump(a.fake)
        board = a.app.new_board("Chew", home="ragchew", show_to="K7ABC")
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        advance(QUIET_SESSION_S + TALLY_QUIET_SESSION_S + 1, a.fake)
        tallies = kinds(a.fake.sent, Tally)
        self.assertEqual([x.path for x in tallies], ["session"])
        self.assertEqual(b.app.freshness(b.board(board.key))[:3], ("fresh", 0, "AG7EW"))

    def test_sealed_boards_need_no_tally(self):
        a, b = self.a, self.b
        board = a.app.new_board("Sealed", sealed=True)
        pump(a.fake)
        a.app.stroke(board, [(10, 10), (200, 20)], 2, 1)
        a.app.send_now(board)
        advance(TALLY_QUIET_S + TALLY_RIDE_S + 2, a.fake)
        self.assertEqual(kinds(a.fake.sent, Tally), [])
        self.assertEqual(a.app.freshness(board)[0], "")


if __name__ == "__main__":
    unittest.main()
