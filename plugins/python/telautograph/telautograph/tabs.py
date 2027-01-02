"""Telautograph in Ragtime's tabs: a Boards tab listing the boards, and a
tab for each board open, with its tools along the top, who drew down the
side and how it stands at the foot. Ragtime makes the controls and asks
for the board's picture when it needs one; this module paints it, turns
the mouse into marks and asks the operator what it needs with Ragtime's
forms. What a mark means, and when it goes, is app.py's.

The canvas has two layers: "board", the background picture and the marks,
painted again when the board changes, and "live", what the operator is
drawing or dragging, painted again at each move of the mouse.
"""

import math
import os
import threading
import time

from ragtime_plugin import ui
from ragtime_plugin.plugin import b64encode

from . import coding, map as mapmod, received
from .coding import Entry

COLOURS = ("#000000", "#d62728", "#1f77b4", "#2ca02c", "#ff7f0e", "#9467bd", "#8c564b", "#7f7f7f")
COLOUR_NAMES = ("black", "red", "blue", "green", "orange", "purple", "brown", "grey")
WIDTHS = (2, 4, 8, 14)              # pen widths, in board units
TEXT_SIZES = (18, 28, 42, 64)       # text heights, in board units
TOOLS = (("pen", "Pen"), ("line", "Line"), ("arrow", "Arrow"), ("box", "Box"), ("ellipse", "Ellipse"),
         ("text", "Text"), ("pin", "Pin"), ("erase", "Erase"), ("move", "Move"))
SHAPES = {"line": coding.LINE, "arrow": coding.ARROW, "box": coding.BOX, "ellipse": coding.ELLIPSE}
FRAME_S = 0.04                      # while marks heard are drawn out
BOARDS = "boards"                   # the Boards tab's id
# Round the paper, the theme's own colour, light or dark; the paper stays
# white, as a whiteboard's would.
BACKGROUND = "@face"
LOCATOR_WORDS = "A locator has 4 or 6 characters, such as CN85 or CN85pm."

# The freshness lamp in a board's corner: up to date, lacking some, not
# confirmed.
LAMPS = {"fresh": "#2ca02c", "missing": "#e8a317", "unconfirmed": "#a0a0a0"}

_WHY = {"channel": "the next burst", "budget": "airtime budget", "throttle": "the gap between bursts",
        "held": "sending held",
        "session": "after a file", "accepted": "handed to Ragtime", "sending": "handed to Ragtime"}


def _tint(colour):
    """A colour halfway to white: what hasn't gone yet."""
    r, g, b = (int(colour[i:i + 2], 16) for i in (1, 3, 5))
    return "#%02x%02x%02x" % tuple((v + 255) // 2 for v in (r, g, b))


def _part(points, f):
    """The first fraction f of a path, by its length."""
    if f >= 1 or len(points) < 2:
        return list(points)
    legs = [math.hypot(x1 - x0, y1 - y0) for (x0, y0), (x1, y1) in zip(points, points[1:])]
    left = sum(legs) * f
    out = [points[0]]
    for (x0, y0), (x1, y1), leg in zip(points, points[1:], legs):
        if leg >= left:
            t = left / leg if leg else 1.0
            out.append((x0 + (x1 - x0) * t, y0 + (y1 - y0) * t))
            return out
        out.append((x1, y1))
        left -= leg
    return out


def _near_path(points, x, y, slack):
    """Is (x, y) within `slack` of the path?"""
    if len(points) == 1:
        (px, py), = points
        return math.hypot(px - x, py - y) <= slack
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        dx, dy = x1 - x0, y1 - y0
        length2 = dx * dx + dy * dy
        t = 0.0 if length2 == 0 else max(0.0, min(1.0, ((x - x0) * dx + (y - y0) * dy) / length2))
        if math.hypot(x0 + t * dx - x, y0 + t * dy - y) <= slack:
            return True
    return False


def _when(t):
    """A time on the Boards tab: the day and the local time."""
    try:
        return time.strftime("%d %b %H:%M", time.localtime(t))
    except (OverflowError, OSError, ValueError):
        return ""


def _clock(t):
    """A time in a board's footer: the local hour and minute."""
    try:
        return time.strftime("%H:%M", time.localtime(t))
    except (OverflowError, OSError, ValueError, TypeError):
        return ""


def freshness_words(app, board):
    """How sure we are we hold the whole board, in words: "" for none."""
    state, count, call, when = app.freshness(board)
    if state == "missing":
        if count:
            return "missing %d batch%s" % (count, "" if count == 1 else "es")
        return "missing its start"
    if state == "fresh":
        who = "your" if call == app.me else "%s's" % call
        return "up to date with %s tally at %s" % (who, _clock(when))
    if state == "unconfirmed":
        return "not confirmed since %s" % _clock(when) if when else "not confirmed yet"
    return ""


def _short(title, most=28):
    return title if len(title) <= most else title[:most - 1] + "…"


class TabsView:
    """The view app.py talks to (show a board, ask for a new one, a
    request heard, a board changed), drawn in Ragtime's tabs."""

    def __init__(self, plugin, app):
        self.plugin = plugin
        self.app = app
        self.boards = {}            # tab id -> BoardTab
        self._by_key = {}           # board key -> tab id
        self._next = 1
        self._sent = {}             # tab id -> {section: what it was last laid out with}
        self.list_open = False
        self.listed = []            # the Boards tab's boards, in its order
        self.picked = None          # the Boards tab's row picked
        self._said_no_tabs = False
        plugin.on_paint(self.paint)
        plugin.on_pointer(self.pointer)
        plugin.on_control(self.control)
        plugin.on_tab_closed(self.tab_closed)

    # --- What app.py calls ------------------------------------------------

    def show(self, board):
        if not self._can():
            return
        if board is None:
            self.show_list()
            return
        tab = self._by_key.get(board.key)
        if tab is None:
            tab = "board%d" % self._next
            self._next += 1
            self.boards[tab] = BoardTab(self, tab, board)
            self._by_key[board.key] = tab
            self._lay_out(tab, self.boards[tab].layout(), new=True)
            self.app.board_shown(board)
        else:
            self._lay_out(tab, self.boards[tab].layout(), focus=True)
        self.boards[tab].hand_over_image()

    def is_open(self, board):
        return board.key in self._by_key

    def show_list(self):
        if not self._can():
            return
        self._lay_out(BOARDS, self._list_layout(), new=not self.list_open, focus=True)
        self.list_open = True

    def ask_new_board(self, call):
        if self._can():
            NewBoard(self, call).ask()

    def request_heard(self, board, call):
        """A station asks for a board of ours: the operator answers."""
        if self._can():
            ask_to_answer(self, board, call)

    def board_changed(self, board):
        tab = self._by_key.get(board.key)
        if tab is not None:
            bt = self.boards[tab]
            self._lay_out(tab, bt.layout())
            self.plugin.refresh(tab, "board")
        if self.list_open:
            self._lay_out(BOARDS, self._list_layout())

    # --- Laying out tabs --------------------------------------------------

    def _can(self):
        if self.plugin.ready and self.plugin.has_tabs:
            return True
        if not self._said_no_tabs:
            self._said_no_tabs = True
            self.plugin.log("This Ragtime shows no plugin tabs: boards are kept, nothing is shown.")
        return False

    def _lay_out(self, tab, layout, new=False, focus=None):
        """Open the tab, or send what changed of its layout."""
        if new:
            self._sent[tab] = dict(layout)
            self.plugin.open_tab(tab, focus=focus, **layout)
            return
        sent = self._sent.setdefault(tab, {})
        changed = {k: v for k, v in layout.items() if sent.get(k) != v}
        if changed or focus:
            sent.update(changed)
            self.plugin.update_tab(tab, focus=focus, **changed)

    def _forget(self, tab):
        self._sent.pop(tab, None)
        bt = self.boards.pop(tab, None)
        if bt is not None:
            self._by_key.pop(bt.board.key, None)
            bt.stop()

    # --- The Boards tab ---------------------------------------------------

    def _list_layout(self):
        app = self.app
        self.listed = app.recent_boards()
        rows = []
        for b in self.listed:
            batches = b.batches()
            last = _when(batches[-1][1]) if batches else ""
            state = []
            if b.closed:
                state.append("closed")
            elif b.locked:
                state.append("locked")
            if b.sealed:
                state.append("sealed")
            fresh, count, _, _ = app.freshness(b)
            if fresh == "missing":
                state.append("missing %d" % count if count else "missing")
            elif fresh == "fresh":
                state.append("up to date")
            waiting = len(app.waiting(b))
            if waiting:
                state.append("%d waiting" % waiting)
            rows.append(ui.cells("%s:%d" % b.key, b.title, b.owner, "D2G" if b.home == "net" else "Ragchew",
                                 len(b.authors()), len(b.live()), last, ", ".join(state)))
        if self.picked not in [r["id"] for r in rows]:
            self.picked = None
        picked = self.picked is not None
        return {
            "title": "Boards",
            "toolbar": [ui.button("open", "Open", enabled=picked),
                        ui.button("delete", "Delete...", enabled=picked,
                                  tip="Deletes the board from this station; others keep theirs"),
                        ui.space(),
                        ui.button("new", "New board..."), ui.stretch()],
            "side": [ui.table("boards", [ui.column("Board"), ui.column("Owner"), ui.column("Where"),
                                         ui.column("Drew", "right"), ui.column("Marks", "right"),
                                         ui.column("Last"), ui.column("State")],
                              rows, value=self.picked)],
            "status": ("%d boards" % len(rows) if len(rows) != 1 else "1 board") if rows
            else "No boards yet: New board... starts one.",
            "canvas": None,
        }

    def _board_of_row(self, row):
        for b in self.listed:
            if "%s:%d" % b.key == row:
                return b
        return None

    def _list_control(self, control, value, what):
        if control == "new":
            self.ask_new_board("")
        elif control == "open":
            board = self._board_of_row(self.picked)
            if board is not None:
                self.show(board)
        elif control == "delete":
            board = self._board_of_row(self.picked)
            if board is not None:
                self.ask_delete(board)
        elif control == "boards":
            self.picked = value
            board = self._board_of_row(value)
            if board is not None and what == "open":
                self.show(board)
            elif board is not None and what == "delete":
                self.ask_delete(board)
            elif board is not None and what == "menu":
                self._row_menu(board)
            self._lay_out(BOARDS, self._list_layout())

    def _row_menu(self, board):
        def picked(item):
            if item == "open":
                self.show(board)
            elif item == "delete":
                self.ask_delete(board)

        self.plugin.popup([ui.item("open", "Open"), ui.separator(), ui.item("delete", "Delete...")],
                          tab=BOARDS, on_pick=picked)

    def ask_delete(self, board):
        """Deleting a board asks first: it can't be undone here."""
        if board.owner == self.app.me:
            words = ("Delete your board \u201c%s\u201d from this station? Stations that heard it keep "
                     "their copies, and they can still draw on it; you won't see what they draw."
                     % _short(board.title, 60))
        else:
            words = ("Delete %s's board \u201c%s\u201d from this station? What is heard of it later is "
                     "let go, unless %s shows it to you again." % (board.owner, _short(board.title, 60), board.owner))
        if self.app.waiting(board) or board.unsent:
            words += " What you drew on it and haven't sent is lost."

        def answered(values):
            if values is not None:
                self.app.delete(board)

        self.plugin.ask("Delete board", text=words, ok="Delete", tab=BOARDS if self.list_open else None,
                        on_answer=answered)

    def board_deleted(self, board):
        tab = self._by_key.get(board.key)
        if tab is not None:
            self.plugin.close_tab(tab)
            self._forget(tab)
        if self.list_open:
            self._lay_out(BOARDS, self._list_layout())

    # --- From Ragtime -----------------------------------------------------

    def paint(self, canvas):
        bt = self.boards.get(canvas.tab)
        if bt is not None:
            bt.paint(canvas)

    def pointer(self, e):
        bt = self.boards.get(e.tab)
        if bt is not None:
            bt.pointer(e)

    def control(self, tab, control, value, what):
        if tab == BOARDS:
            self._list_control(control, value, what)
            return
        bt = self.boards.get(tab)
        if bt is not None:
            bt.control(control, value)

    def tab_closed(self, tab):
        if tab == BOARDS:
            self.list_open = False
            self._sent.pop(tab, None)
            return
        bt = self.boards.get(tab)
        if bt is not None:
            self.app.send_now(bt.board)
        self._forget(tab)


class BoardTab:
    """One open board: its controls, its picture, and the mouse on it."""

    def __init__(self, view, tab, board):
        self.view = view
        self.plugin = view.plugin
        self.app = view.app
        self.tab = tab
        self.board = board
        self.tool = "pen"
        self.colour = 0
        self.width = 1
        self.drag = None
        self.size = (coding.WIDTH * 0.75, coding.HEIGHT * 0.75)
        self._frame = None
        self._map_thread = None

    def stop(self):
        if self._frame is not None:
            self._frame.cancel()
            self._frame = None

    # --- The controls -----------------------------------------------------

    def layout(self):
        b, app = self.board, self.app
        waiting = app.waiting(b)
        return {
            "title": _short(b.title),
            "toolbar": [
                ui.choice("tool", [ui.option(n, label) for n, label in TOOLS], value=self.tool),
                ui.space(),
                ui.choice("colour", [ui.option(str(i), "", colour=c, tip=COLOUR_NAMES[i])
                                     for i, c in enumerate(COLOURS)], value=str(self.colour)),
                ui.space(),
                ui.choice("width", [ui.option(str(i), "•" * (i + 1), tip="Pen width %d, or text size %d" % (i + 1, i + 1))
                                    for i in range(len(WIDTHS))], value=str(self.width)),
                ui.stretch(),
                ui.menu("board", "Board", self._board_menu()),
                ui.button("send", "Send now", enabled=bool(waiting),
                          tip="Send what waits now, not after the quiet"),
            ],
            "side": self._who(),
            "status": self._status(waiting),
            "canvas": ui.canvas(background=BACKGROUND, layers=["board", "live"]),
        }

    def _who(self):
        b = self.board
        hidden = self.app.hidden_here(b)
        side = [ui.label("Who")]
        for author in b.authors():
            held, top = b.heard_of(author)
            text = author if held == top else "%s (%d of %d)" % (author, held, top)
            side.append(ui.check("who:" + author, text, author not in hidden,
                                 tip="Untick to hide %s's marks here only" % author))
        late = len(b.after_lock())
        if late:
            side.append(ui.label("%d after the lock" % late))
        return side

    def _status(self, waiting):
        b, app = self.board, self.app
        parts = []
        if waiting:
            parts.append("Waiting: %d, about %d bytes (goes after %d s quiet, or Send now)"
                         % (len(waiting), app.waiting_bytes(b), int(app.quiet_s(b))))
        else:
            parts.append("Nothing waiting")
        going = app.going(b)
        if going:
            whys = sorted({why for _, why in going})
            parts.append("%d on the way (%s)" % (len(going), ", ".join(_WHY.get(w, w) for w in whys)))
        elif b.unsent and b.home == "ragchew":
            parts.append("%d to go when shown in a ragchew" % len(b.unsent))
        parts.append(app.where(b))
        for words in (freshness_words(app, b), app.seal_words(b), app.request_words(b)):
            if words:
                parts.append(words)
        if b.locator:
            parts.append("pinned at %s" % b.locator)
        if b.closed:
            parts.append("closed")
        elif b.locked:
            parts.append("locked")
        if b.batches():
            parts.append("stamp %04X" % b.stamp(b.unsent))
        return "  ·  ".join(parts)

    def _board_menu(self):
        b, app = self.board, self.app
        mine = b.owner == app.me
        can = mine and not b.closed
        items = [ui.item("lock", "Unlock" if b.locked else "Lock", enabled=can),
                 ui.item("place", "Pin on Globus...", enabled=can),
                 ui.item("close", "Close the board", enabled=can)]
        if mine:
            for call, _, _ in app.asks(b):
                items.append(ui.item("answer:" + call, "Answer %s's request..." % call))
        else:
            items.append(ui.separator())
            items.append(ui.item("request", "Request this board from %s" % b.owner,
                                 enabled=app.can_request(b) and app.request_wait_s(b) == 0))
        items.append(ui.item("bg-map", "Map my location..."))
        return items

    def control(self, control, value):
        b, app = self.board, self.app
        if control == "tool":
            self.tool = value
            self.drag = None
        elif control == "colour":
            self.colour = int(value)
        elif control == "width":
            self.width = int(value)
        elif control == "send":
            app.send_now(b)
        elif control.startswith("who:"):
            app.hide_author_here(b, control[4:], not value)
        elif control == "board":
            self.board_item(value)
        # The choices stay as the operator left them.
        self.view._lay_out(self.tab, self.layout())

    def board_item(self, value):
        """An item of the Board menu, picked there or on the right-click menu."""
        b, app = self.board, self.app
        if value == "lock":
            app.set_locked(b, not b.locked)
        elif value == "place":
            self.ask_place()
        elif value == "close":
            self.plugin.confirm('Close "%s"? Nobody can draw on it after.' % b.title, ok="Close the board",
                                cancel="Keep it open", tab=self.tab,
                                on_answer=lambda yes: app.close(b) if yes else None)
        elif value == "request":
            app.request(b)
        elif value == "bg-map":
            self.ask_map()
        elif value and value.startswith("answer:"):
            ask_to_answer(self.view, b, value[7:])


    # --- The background picture ──────────────────────────────────────────

    def _image_id(self):
        return "bg-" + self.tab

    def _available_images(self):
        """The pictures in the received folder that can be used, sorted."""
        folder = received.default_folder()
        return [n for n in received.images(folder) if received.read_image(folder, n)]

    def _image_bytes(self):
        """The board's background picture, or None if it isn't usable."""
        name = self.board.background
        if not name:
            return None
        return received.read_image(received.default_folder(), name)

    def ask_background(self):
        """Ask for the background picture, as radio buttons for the PNGs
        in the received folder."""
        names = self._available_images()
        start = self.board.background
        if start not in names:
            start = ""
        options = [ui.option(n, n) for n in names]
        options.append(ui.option("", "No background"))

        def answered(values):
            if values is None:
                return
            self._set_background(values.get("name", "") or "")

        self.plugin.ask("Use background",
                    text="Pick the picture from Ragtime received that goes behind this board.",
                    fields=[ui.choice_field("name", options, value=start, label="Picture"),
                            ui.note_field("Only usable PNGs are listed.")],
                        ok="Use", tab=self.tab, on_answer=answered)

    def hand_over_image(self):
        """Hand the background to Ragtime, under this tab's own id."""
        png = self._image_bytes()
        if not png:
            return

        def refused(e):
            self.plugin.tell("That picture couldn't be used: %s" % e.message, title="Background")

        self.plugin.request("tab.image", {"image": self._image_id(), "png": b64encode(png)},
                            on_error=refused)

    def _set_background(self, name):
        """Set the board's background, keeping it on disk and on the canvas."""
        b = self.board
        if b.background == name:
            return
        b.background = name
        self.app.store.note(b, background=name)
        self.hand_over_image()
        self.app.changed(b)

    def ask_map(self):
        """Ask where to make the map, then make it."""
        mine = (self.plugin.locator or "").strip()
        options = []
        start = "type"
        if mine:
            options.append(ui.option(mine, "This station's grid (%s)" % mine))
            start = mine
        options.append(ui.option("type", "Type a grid"))

        def answered(values):
            if values is None:
                return
            loc = (values.get("locator") or "").strip() if values.get("grid") == "type" else mine
            if not loc or not coding.pack_locator(loc):
                self.plugin.ask("Map my location", text=LOCATOR_WORDS, cancel=None, tab=self.tab,
                                on_answer=lambda _: self.ask_map())
                return
            name = mapmod.map_name(loc)

            def confirm(yes):
                if yes:
                    self._make_map(loc)

            self.plugin.confirm("Make the map of %s? It will be saved in the Ragtime received "
                                "folder as \u201c%s\u201d, and used behind this board. Please wait a moment while it is generated." % (loc.upper(), name),
                                ok="Make the map", cancel="Not now", title="Map my location",
                                tab=self.tab, on_answer=confirm)

        self.plugin.ask("Map my location",
                        text="A map of the grid, drawn from OpenTopoMap and saved in Ragtime received, used as background to this board.",
                        fields=[ui.choice_field("grid", options, value=start, label="Map from"),
                                ui.text_field("locator", "Locator", max=6, value=mine, when=("grid", "type")),
                                ui.note_field("Fetched from OpenTopoMap and saved in Ragtime received, background to this board.")],
                        ok="Make the map", tab=self.tab, on_answer=answered)

    def _make_map(self, loc):
        """Make the map on a worker thread; the plugin thread keeps its state."""
        cache_dir = os.path.join(os.path.expanduser("~"), ".cache", "telautograph_tiles")

        def work():
            try:
                lat, lon = mapmod.grid_to_latlon(loc)
                path = mapmod.fetch_board_map_png(lat, lon, 15.0, loc, cache_dir)
            except Exception as e:
                self.plugin.call_soon(self._map_failed, str(e))
                return
            self.plugin.call_soon(self._map_made, os.path.basename(path))

        self._map_thread = threading.Thread(target=work, daemon=True, name="map-" + loc)
        self._map_thread.start()

    def _map_made(self, name):
        """The map is made: wear it, or keep it if this tab went away."""
        b = self.board
        if self.tab not in self.view.boards:
            b.background = name
            self.app.store.note(b, background=name)
            self.app.changed(b)
            return
        self._set_background(name)

    def _map_failed(self, message):
        """The map couldn't be made: say so, and keep the old picture."""
        self.plugin.tell("The map couldn't be made: %s" % message,
                         title="Map my location", tab=self.tab)

    def ask_place(self, value=None):
        b = self.board

        def answered(values):
            if values is None:
                return
            loc = values.get("locator", "").strip()
            if loc and not coding.pack_locator(loc):
                self.plugin.ask("Pin on Globus", text=LOCATOR_WORDS, cancel=None, tab=self.tab,
                                on_answer=lambda _: self.ask_place(loc))
                return
            self.app.set_place(b, loc)

        self.plugin.ask("Pin on Globus", text="Where on Globus the board's pin goes.",
                        fields=[ui.text_field("locator", "Locator", max=6,
                                              value=(b.locator or self.plugin.locator or "") if value is None else value),
                                ui.note_field("4 or 6 characters; empty takes the pin off.")],
                        ok="Pin", tab=self.tab, on_answer=answered)

    # --- Geometry ---------------------------------------------------------

    def _fit(self):
        """(scale, x, y): the board's units to the canvas's, centred."""
        w, h = self.size
        s = max(1e-3, min(w / float(coding.WIDTH), h / float(coding.HEIGHT)))
        return s, (w - coding.WIDTH * s) / 2.0, (h - coding.HEIGHT * s) / 2.0

    def to_board(self, x, y):
        s, ox, oy = self._fit()
        return ((x - ox) / s, (y - oy) / s)

    def to_screen(self, points):
        s, ox, oy = self._fit()
        return [(ox + x * s, oy + y * s) for x, y in points]

    # --- Painting ---------------------------------------------------------

    def paint(self, c):
        self.size = (c.width, c.height)
        if c.layer == "board":
            self.paint_board(c)
        elif c.layer == "live":
            self.paint_live(c)

    def shown(self):
        """[(Drawn, waiting, fraction)] on the board, the lowest first."""
        b = self.board
        hidden = self.app.hidden_here(b)
        arriving = self.app.drawing_out(b)
        out = []
        for d, waiting in self.app.shown(b):
            if d.ref.author in hidden:
                continue
            f = 1.0 if waiting else arriving.get(d.ref, 1.0)
            if f > 0:
                out.append((d, waiting, f))
        return out, bool(arriving)

    def paint_board(self, c):
        s, ox, oy = self._fit()
        c.pen("@grey", 1)
        c.brush("#ffffff")
        c.rect(ox, oy, coding.WIDTH * s, coding.HEIGHT * s)
        with c.saved():
            c.clip(ox, oy, coding.WIDTH * s, coding.HEIGHT * s)
            png = self._image_bytes()
            if png:
                c.image(self._image_id(), ox, oy, coding.WIDTH * s, coding.HEIGHT * s)
            moving = self.drag["what"] if self.drag and self.drag.get("tool") == "move" else None
            shown, arriving = self.shown()
            for d, waiting, f in shown:
                if moving is not None and ((moving[0] == "pend" and moving[1] is d.entry)
                                           or (moving[0] == "ref" and moving[1] == d.ref)):
                    continue
                self.draw(c, d.entry, d.points, waiting, f)
            self.paint_lamp(c, s, ox, oy)
        if arriving and self._frame is None:
            self._frame = self.plugin.after(FRAME_S, self._next_frame)

    def paint_lamp(self, c, s, ox, oy):
        """The freshness lamp in the board's top right corner, with the
        board's stamp beside it."""
        b = self.board
        colour = LAMPS.get(self.app.freshness(b)[0])
        if colour is None or not b.batches():
            return
        r = 5
        x, y = ox + coding.WIDTH * s - r - 8, oy + r + 8
        c.pen("#606060", 1)
        c.brush(colour)
        c.circle(x, y, r)
        c.font(10, family="mono")
        c.text_colour("#808080")
        c.text(x - r - 5, y, "%04X" % b.stamp(b.unsent), anchor="e")

    def _next_frame(self):
        self._frame = None
        if self.tab in self.view.boards:
            self.plugin.refresh(self.tab, "board")

    def paint_live(self, c):
        d = self.drag
        if d is None:
            return
        s, ox, oy = self._fit()
        c.clip(ox, oy, coding.WIDTH * s, coding.HEIGHT * s)
        if d["tool"] == "pen":
            w = max(1.0, WIDTHS[self.width] * s)
            c.pen(COLOURS[self.colour], w, cap="round", join="round")
            c.brush(None)
            pts = self.to_screen(d["path"])
            if len(pts) == 1:
                c.pen(None)
                c.brush(COLOURS[self.colour])
                c.circle(pts[0][0], pts[0][1], w / 2)
            else:
                c.lines(pts)
        elif d["tool"] in SHAPES and d.get("end") is not None:
            (x0, y0), (x1, y1) = self.to_screen([d["start"], d["end"]])
            c.pen("#000000", 1, dash=(4, 3))
            c.brush(None)
            if d["tool"] == "box":
                c.rect(min(x0, x1), min(y0, y1), abs(x1 - x0), abs(y1 - y0))
            elif d["tool"] == "ellipse":
                c.ellipse(min(x0, x1), min(y0, y1), abs(x1 - x0), abs(y1 - y0))
            else:
                c.line(x0, y0, x1, y1)
        elif d["tool"] == "move":
            kind, thing = d["what"]
            dx, dy = d["last"][0] - d["from"][0], d["last"][1] - d["from"][1]
            for drawn, waiting, f in self.shown()[0]:
                if (kind == "pend" and drawn.entry is thing) or (kind == "ref" and drawn.ref == thing):
                    with c.saved():
                        c.translate(dx, dy)
                        self.draw(c, drawn.entry, drawn.points, waiting, 1.0)

    def draw(self, c, e, points, pending, part=1.0):
        s = self._fit()[0]
        if part < 1.0 and e.kind in (coding.STROKE, coding.SHAPE):
            if e.kind == coding.STROKE or e.shape in (coding.LINE, coding.ARROW):
                points = _part(points, part)
                if e.kind == coding.SHAPE and len(points) < 2:
                    return
            else:
                (x0, y0), (x1, y1) = points
                points = [(x0, y0), (x0 + (x1 - x0) * part, y0 + (y1 - y0) * part)]
        xy = self.to_screen(points)
        colour = _tint(COLOURS[e.colour]) if pending else COLOURS[e.colour]
        w = max(1.0, WIDTHS[e.width] * s)
        dash = (6, 4) if pending and w < 4 else None       # wide dashes look broken: the tint says it
        if e.kind == coding.STROKE:
            if len(xy) == 1:
                c.pen(None)
                c.brush(colour)
                c.circle(xy[0][0], xy[0][1], w / 2)
            else:
                c.pen(colour, w, dash=dash, cap="butt" if dash else "round", join="round")
                c.brush(None)
                c.lines(xy)
        elif e.kind == coding.SHAPE:
            c.pen(colour, w, dash=dash, cap="butt" if dash else "round", join="round")
            c.brush(None)
            (x0, y0), (x1, y1) = xy
            if e.shape == coding.BOX:
                c.rect(min(x0, x1), min(y0, y1), abs(x1 - x0), abs(y1 - y0))
            elif e.shape == coding.ELLIPSE:
                c.ellipse(min(x0, x1), min(y0, y1), abs(x1 - x0), abs(y1 - y0))
            elif e.shape == coding.ARROW:
                self._arrow(c, x0, y0, x1, y1, w, colour)
            else:
                c.line(x0, y0, x1, y1)
        elif e.kind == coding.TEXT:
            size = max(6, TEXT_SIZES[e.size] * s)
            c.font(size, italic=pending)
            c.text_colour(colour)
            c.text(xy[0][0], xy[0][1], e.text)
        elif e.kind == coding.PIN:
            x, y = xy[0]
            r = max(4.0, 7 * s)
            c.pen("#000000", 1, dash=(3, 2) if pending else None)
            c.brush("#d62728")
            c.circle(x, y, r)
            if e.text:
                c.font(max(8, 18 * s))
                c.text_colour("#000000")
                c.text(x + r + 3, y, e.text, anchor="w")

    @staticmethod
    def _arrow(c, x0, y0, x1, y1, w, colour):
        length = math.hypot(x1 - x0, y1 - y0)
        if length < 1e-6:
            return
        ux, uy = (x1 - x0) / length, (y1 - y0) / length
        head, back, out = 4 * w + 4, 4 * w + 6, 1.5 * w + 3
        head = min(head, length)
        bx, by = x1 - ux * head, y1 - uy * head
        c.line(x0, y0, bx, by)
        c.pen(None)
        c.brush(colour)
        wx, wy = x1 - ux * back, y1 - uy * back
        c.polygon([(x1, y1), (wx - uy * out, wy + ux * out), (bx, by), (wx + uy * out, wy - ux * out)])

    # --- The mouse --------------------------------------------------------

    def target(self, x, y):
        """What is under the pointer, the topmost: ("ref", Ref) or ("pend",
        Entry), or None."""
        s = self._fit()[0]
        for d, waiting, _ in reversed(self.shown()[0]):
            if self._hit(d.entry, self.to_screen(d.points), x, y, s):
                return ("pend", d.entry) if waiting else ("ref", d.ref)
        return None

    @staticmethod
    def _hit(e, xy, x, y, s):
        slack = 4 + max(1.0, WIDTHS[e.width] * s) / 2
        if e.kind == coding.STROKE:
            return _near_path(xy, x, y, slack)
        if e.kind == coding.SHAPE:
            (x0, y0), (x1, y1) = xy
            if e.shape in (coding.LINE, coding.ARROW):
                return _near_path(xy, x, y, slack)
            return min(x0, x1) - slack <= x <= max(x0, x1) + slack and min(y0, y1) - slack <= y <= max(y0, y1) + slack
        if e.kind == coding.TEXT:
            size = max(6, TEXT_SIZES[e.size] * s)
            tx, ty = xy[0]
            return tx - 4 <= x <= tx + 0.6 * size * max(1, len(e.text)) + 4 and ty - 4 <= y <= ty + 1.3 * size + 4
        if e.kind == coding.PIN:
            r = max(4.0, 7 * s)
            px, py = xy[0]
            return math.hypot(px - x, py - y) <= r + 4
        return False

    def pointer(self, ev):
        if ev.what == "down" and ev.button == "right":
            self.context(ev.x, ev.y)
        elif ev.what == "down" and ev.button == "left":
            self.press(ev.x, ev.y)
        elif ev.what == "move" and ev.button == "left":
            self.motion(ev.x, ev.y)
        elif ev.what == "up" and ev.button == "left":
            self.release(ev.x, ev.y)

    def press(self, x, y):
        b, app = self.board, self.app
        if not app.can_draw(b):
            self.plugin.bell()
            return
        tool = self.tool
        p = self.to_board(x, y)
        if tool == "pen":
            self.drag = {"tool": "pen", "path": [p]}
            self.plugin.refresh(self.tab, "live")
        elif tool in SHAPES:
            self.drag = {"tool": tool, "start": p, "end": None}
        elif tool == "text":
            colour, size = self.colour, self.width
            self.plugin.ask("Text", fields=[ui.text_field("words", "Words for the board", max=120)], tab=self.tab,
                            on_answer=lambda v: v and v.get("words") and app.add(b, Entry(
                                coding.TEXT, colour=colour, size=size, points=[coding.clamp_point(*p)],
                                text=v["words"][:120])))
        elif tool == "pin":
            self.plugin.ask("Pin", fields=[ui.text_field("note", "A short note for the pin", max=60)], tab=self.tab,
                            on_answer=lambda v: v is not None and app.add(b, Entry(
                                coding.PIN, points=[coding.clamp_point(*p)], text=v.get("note", "")[:60])))
        elif tool == "erase":
            self.erase_at(x, y)
        elif tool == "move":
            what = self.target(x, y)
            if what is not None and (what[0] == "pend" or app.is_mine(what[1])):
                self.drag = {"tool": "move", "what": what, "from": (x, y), "last": (x, y)}
                self.plugin.refresh(self.tab)

    def motion(self, x, y):
        d = self.drag
        if d is None:
            return
        if d["tool"] == "pen":
            d["path"].append(self.to_board(x, y))
        elif d["tool"] in SHAPES:
            d["end"] = self.to_board(x, y)
        elif d["tool"] == "move":
            d["last"] = (x, y)
        self.plugin.refresh(self.tab, "live")

    def release(self, x, y):
        d, self.drag = self.drag, None
        if d is None:
            return
        b, app = self.board, self.app
        if d["tool"] == "pen":
            app.stroke(b, d["path"], self.colour, self.width)
            self.plugin.refresh(self.tab)
        elif d["tool"] in SHAPES:
            start, end = coding.clamp_point(*d["start"]), coding.clamp_point(*self.to_board(x, y))
            if start != end:
                app.add(b, Entry(coding.SHAPE, colour=self.colour, width=self.width, shape=SHAPES[d["tool"]],
                                 points=[start, end]))
            self.plugin.refresh(self.tab, "live")
        elif d["tool"] == "move":
            s = self._fit()[0]
            dx = (x - d["from"][0]) / s
            dy = (y - d["from"][1]) / s
            kind, what = d["what"]
            if kind == "pend":
                what.points = [coding.clamp_point(px + dx, py + dy) for px, py in what.points]
                app.changed(b)
            else:
                app.move(b, what, dx, dy)
            self.plugin.refresh(self.tab)

    def erase_at(self, x, y):
        b, app = self.board, self.app
        what = self.target(x, y)
        if what is None:
            return
        kind, thing = what
        if kind == "pend":
            app.drop_pending(b, thing)
        elif app.is_mine(thing):
            app.erase(b, [thing])
        elif b.owner == app.me:
            self.plugin.confirm("Hide %s's mark for everyone?" % thing.author, ok="Hide it", cancel="Keep it",
                                tab=self.tab, on_answer=lambda yes: app.hide(b, thing) if yes else None)
        else:
            self.plugin.bell()

    def context(self, x, y):
        b, app = self.board, self.app
        what = self.target(x, y)
        items = []
        ref = what[1] if what is not None and what[0] == "ref" else None
        if ref is not None:
            items.append(ui.item("hide_here", "Hide %s's marks here" % ref.author))
            if b.owner == app.me and not app.is_mine(ref):
                items.append(ui.item("hide_all", "Hide this mark for everyone"))
        items.append(ui.item("send", "Send now", enabled=bool(app.waiting(b))))
        items.append(ui.separator())
        items.extend(self._board_menu())
        items.append(ui.separator())
        items.append(ui.item("bg-use", "Use background..."))
        items.append(ui.item("bg-none", "No background", checked=not b.background))

        def picked(item):
            if item == "hide_here":
                app.hide_author_here(b, ref.author, True)
            elif item == "hide_all":
                app.hide(b, ref)
            elif item == "send":
                app.send_now(b)
            elif item == "bg-none":
                self._set_background("")
            elif item == "bg-use":
                self.ask_background()
            elif item is not None:
                self.board_item(item)
                self.view._lay_out(self.tab, self.layout())

        self.plugin.popup(items, tab=self.tab, on_pick=picked)


class NewBoard:
    """The New board form, asked again with what was typed when it won't
    do."""

    def __init__(self, view, call):
        self.view = view
        self.plugin = view.plugin
        self.app = view.app
        self.call = call if call and call != self.app.me else ""

    def ask(self, values=None):
        app, call = self.app, self.call
        v = values or {}
        may = bool(self.plugin.seals)
        fields = [ui.text_field("title", "Title", value=v.get("title", "Board with %s" % call if call else ""),
                                max=120),
                  ui.check_field("pin", "Pin on Globus", checked=v.get("pin", False)),
                  ui.text_field("locator", "Locator", value=v.get("locator", self.plugin.locator or ""), max=6,
                                when=("pin", True))]
        if call:
            fields += [ui.choice_field("home", [ui.option("net", "On D2G, where anyone may join"),
                                                ui.option("ragchew", "Only in a ragchew with %s" % call)],
                                       value=v.get("home", "ragchew" if app.partner == call else "net"),
                                       label="Where"),
                       ui.check_field("invite", "Show it to %s" % call, checked=v.get("invite", True)),
                       ui.note_field("A ragchew board goes only to the station you show it to, in a ragchew.")]
        # Seals cost airtime: off unless asked for, and only on D2G.
        fields.append(ui.check_field("sealed", "Seal this board", checked=v.get("sealed", False), enabled=may,
                                     when=("home", "net") if call else None))
        fields.append(ui.note_field(
            "On D2G, stations that miss marks ask for them again. Each seal is a burst of its own: about one "
            "more for every batch, 5 to 10 s at the slow gears." if may else
            "Sealing is off for Telautograph in Ragtime's Settings > Plugins (May seal)."))
        self.plugin.ask("New board", fields=fields, ok="Open board", on_answer=self.answered)

    def answered(self, values):
        if values is None:
            return
        title = values.get("title", "").strip() or "Board"
        locator = values.get("locator", "").strip() if values.get("pin") else ""
        if locator and not coding.pack_locator(locator):
            self.plugin.ask("New board", text=LOCATOR_WORDS, cancel=None, on_answer=lambda _: self.ask(values))
            return
        home = values.get("home", "net")
        show = self.call if self.call and (values.get("invite") or home == "ragchew") else None
        try:
            board = self.app.new_board(title, locator=locator, sealed=bool(values.get("sealed")) and home == "net",
                                       home=home, show_to=show)
        except RuntimeError as e:
            self.plugin.tell(str(e), title="New board")
            return
        self.view.show(board)


def ask_to_answer(view, board, call):
    """Another station asks for a board of ours: send it what it lacks,
    or not."""
    app = view.app
    found = [a for a in app.asks(board) if a[0] == call]
    if not found:
        return
    _, batches, size = found[0]
    how = "sealed, on D2G" if app.seals(board) else "on D2G"
    view.plugin.ask(
        "%s asks for a board" % call,
        text="%s asks for your board %s.\n\nIt lacks %d batch%s, about %d bytes, which go again %s for anyone to "
             "hear, out of your airtime budget." % (call, board.title, batches, "" if batches == 1 else "es", size, how),
        ok="Send it", cancel="Not now", tab=view._by_key.get(board.key),
        on_answer=lambda values: app.answer_request(board, call, values is not None))


__all__ = ["TabsView", "BoardTab", "NewBoard", "COLOURS", "WIDTHS", "TOOLS"]
