# Ragtime plugins, API version 1

A plugin is a program of its own that Ragtime starts and talks to over
the plugin's standard input and output. Ragtime is the plugin's radio:
the plugin hands it bytes to send and gets back what other stations
sent it, with who sent them and how the sending went. The plugin never
talks to data2g-host, the rig or anything else on the air.

Python is the first-class language (the `ragtime_plugin` package in
`plugins/python/`, "The Python package" below), but the wire below is
all there is, so a plugin in any language can speak it directly.

This page is the contract. API version 1 is what it describes, and it
stays as written: later versions add methods and optional fields, and
never change or remove these. A plugin ignores fields and notifications
it doesn't know, and Ragtime does the same.

What goes on the air is in [PROTOCOL.md](PROTOCOL.md), "Apps": the App
record (`0x50`) and the app number table.

## The shape of it

- **A plugin is a child process.** Ragtime starts it from its manifest
  (Installing, below) and stops it when Ragtime quits or the operator
  turns it off. A plugin that crashes is restarted once, then waits for
  the operator. **Restart** in Settings > Plugins starts an enabled but
  stopped plugin (or restarts a running one), then asks it to show its
  window or tab after its hello. Normal automatic startup leaves focus alone.
- **Messages are JSON-RPC 2.0, one per line.** Each message is one JSON
  object in UTF-8 on a line of its own, ended by `\n`. JSON escapes any
  newline inside a string, so a line is always one message. Ragtime
  writes to the plugin's stdin and reads its stdout. Both sides send
  requests (with an `id`, answered by a result or an error) and
  notifications (no `id`, never answered).
- **stderr is the plugin's log.** Ragtime keeps the last 200 lines, shows
  them in Settings > Plugins and puts them in a saved report.
- **Bytes are base64.** Every field that carries the plugin's own bytes
  (`data`) is standard base64 (RFC 4648, with `=` padding) in a JSON
  string. Text meant for people (`notice`, labels) is plain JSON
  strings.
- **Callsigns** are upper case, as data2g-host takes them: 1 to 10 of
  `A`-`Z`, `0`-`9`, `/` and `-`.
- **Times** are Unix seconds, UTC.

A first exchange, plugin lines marked `>`, Ragtime's `<`:

    > {"jsonrpc":"2.0","id":1,"method":"hello","params":{"api":1,"app":1,"name":"Radio Arcade","version":"0.9.0","max_data":224}}
    < {"jsonrpc":"2.0","id":1,"result":{"api":1,"ragtime":"0.5.0","call":"AG7EW","locator":"CN85pm","max_data":{"broadcast":224,"session":224}}}
    < {"jsonrpc":"2.0","method":"transport","params":{"host":"up","broadcast":{"ready":true,"mode":"n10-r1/2"},"session":{"up":false},"budget":{"seconds_left":60.0,"window_s":600}}}
    > {"jsonrpc":"2.0","id":2,"method":"send","params":{"path":"broadcast","to":"K7ABC","data":"AQIDBAUGBwgJ","notice":"invites K7ABC to tic-tac-toe","start":true}}
    < {"jsonrpc":"2.0","id":2,"result":{"id":17,"state":"accepted"}}
    < {"jsonrpc":"2.0","method":"send.state","params":{"id":17,"state":"queued","why":"channel"}}
    < {"jsonrpc":"2.0","method":"send.state","params":{"id":17,"state":"transmitted","time":1795905000}}

## Starting: `hello`

The plugin's first request. Until it is answered, Ragtime takes no other
request from the plugin (error `-32002`) and sends it nothing.

Params:

| Field | Type | Meaning |
| --- | --- | --- |
| `api` | number | The API version the plugin speaks: 1 |
| `app` | number | Its app number, as its manifest names it (PROTOCOL.md, "App numbers") |
| `name` | string | Its name, for people |
| `version` | string | Its own version |
| `commit` | string, optional | The git commit it was built from, 4 to 40 hex digits, when it knows. Settings > Plugins marks one that differs from its plugin.json's: a copy changed since it was installed |
| `max_data` | number, optional | The largest message the plugin will send, in bytes. Ragtime answers with what it allows, never more than this |

Result:

| Field | Type | Meaning |
| --- | --- | --- |
| `api` | number | The API version Ragtime will speak with this plugin: the plugin's, or an error if Ragtime doesn't speak it |
| `ragtime` | string | Ragtime's version |
| `call` | string | This station's callsign; empty when the operator hasn't set one (nothing can be sent then) |
| `locator` | string | This station's Maidenhead locator, 4 or 6 characters, or empty |
| `max_data` | object | `broadcast` and `session`: the most bytes of `data` one `send` may carry on each path (below) |
| `seals` | boolean | Whether it may send sealed (Sealed sends, below): its manifest asks for seals and the operator lets it |
| `tabs` | boolean | Whether this Ragtime shows plugins' tabs (Tabs, below). A Ragtime without them leaves it out |
| `theme` | object | Light or dark, and the theme's colours (Light and dark, below) |

An `api` Ragtime doesn't speak gets error `-32003`, and Ragtime says so
in Settings > Plugins. An `app` other than the manifest's gets `-32004`.

### The largest message: `max_data`

Ragtime promises that any `send` whose `data` is at most `max_data`
bytes fits, whatever the `to`. A `notice` takes room from the same
budget: `data` bytes + `notice` bytes + 1 must be at most `max_data`.

On D2G a frame is at most 255 bytes and a record never spans two
frames, so the room is what is left of 255 after the frame's first byte,
the record's header (with this station's callsign) and the App record's
own fields with the longest `to` (a 10-character call). That is 229
bytes for a five-character call such as AG7EW, and never less than 225.
In a ragchew the room is 4,096 bytes. Each is then capped at the
plugin's own `max_data`.

When the operator changes the callsign, the room changes; Ragtime then
sends `limits` (below) with the new figures. It never shrinks below 225
on D2G.

## Sending: `send`

Params:

| Field | Type | Meaning |
| --- | --- | --- |
| `path` | string | `"broadcast"` (on the D2G net, every station hears it) or `"session"` (in the ragchew under way, to its partner only) |
| `to` | string, optional | The station it is for. On D2G it is a label every station sees, as an `@` line is; in a ragchew it must be the partner, or left out |
| `data` | string | The plugin's bytes, base64. May be empty when there is a notice |
| `notice` | string, optional | Words Ragtime shows people in the Broadcast or Session tab, on every Ragtime that hears it, whether it has the plugin or not: "invites K7ABC to tic-tac-toe". At most 48 bytes of UTF-8 |
| `start` | boolean, optional | Ask a Ragtime that has this plugin, but not running, to start it for this message (it holds the message for up to 2 minutes while it starts). Default false |
| `sealed` | boolean, optional | On D2G, seal it: stations that miss it ask for it again, as for a sealed chat line (Sealed sends, below). Ignored in a ragchew, whose stream is reliable. Default false |

The result says Ragtime took it, or why not:

| Field | Type | Meaning |
| --- | --- | --- |
| `id` | number | Ragtime's number for this message, named by every `send.state` about it |
| `state` | string | `"accepted"` or `"rejected"` |
| `reason`, `retry`, `after_s` | | When rejected: as in `send.state` |

A malformed request (a field of the wrong type, `data` that isn't
base64) is a JSON-RPC error (`-32602`), not a rejection.

### What happens to it: `send.state`

A notification, each time a message's state changes. A message moves
forward through these and never back:

| State | Meaning |
| --- | --- |
| `accepted` | Ragtime took it: it fits, its path and `to` make sense, and the plugin may send. Only in `send`'s result |
| `queued` | It waits its turn. `why` says for what: `channel` (the next burst, or the host is busy with another station), `budget` (the plugin's airtime budget, below; `after_s` says when there is room), `session` (the ragchew's stream is busy with a file; the message goes in ahead of more file bytes) or `held` (sending is held: `held` says why). It may come again with another `why` |
| `transmitted` | It went on the air. On D2G: data2g-host has sent the burst carrying it (the burst's ACKMODE answer, PROTOCOL.md "Broadcast"). In a ragchew: the host has read it from the stream, so it will go in the next burst. `time` says when, and `made` is the time in the record's header, which the far end's `message` gives as `time`: a plugin that orders things by when they were sent uses it, so every station agrees |
| `sealed` | Sent sealed, on D2G only: the seal listing it has gone, so a station that missed it can ask for it. It comes after `transmitted`, a minute or so later, and not at all if the seal never goes |
| `delivered` | In a ragchew only: the far end's host has acknowledged it (data2g-host's `BUFFER` count, PROTOCOL.md "Sessions"). Nothing on D2G is ever delivered: nobody acknowledges a broadcast |
| `rejected` | It will never go. `reason` says why, `retry` what to do |

A message is rejected either at once (in `send`'s result) or later,
from `queued`: when it can't go after all. Once `transmitted` it can't
be rejected, but a ragchew message transmitted and never `delivered` is
lost with the ragchew; the `session` event that ends it says so.

`retry` tells the plugin whether sending the same thing again could work:

| `retry` | Meaning |
| --- | --- |
| `"no"` | Not as it is: the message itself is wrong (`too_big`, `bad_to`, `bad_notice`, `bad_app`, `no_seals`) |
| `"after"` | Wait `after_s` seconds, then try (`budget`, `queue_full`) |
| `"when_ready"` | Wait for a `transport` notification that says the path is ready, then try (`host_down`, `no_session`, `session_ended`, `held`, `not_sent`) |

`reason` is one of:

| `reason` | Meaning |
| --- | --- |
| `too_big` | `data` and `notice` over `max_data` |
| `bad_to` | Not a callsign, or not the ragchew's partner |
| `bad_notice` | Over 48 bytes, or with control characters |
| `bad_app` | The plugin's app number isn't one its manifest names |
| `budget` | The plugin's airtime is spent for now |
| `queue_full` | 8 of its messages are waiting already |
| `host_down` | Ragtime isn't connected to data2g-host |
| `no_session` | `path` is `"session"` with no ragchew up |
| `session_ended` | The ragchew ended before it went |
| `held` | Sending is held; `held` (below) says why |
| `not_sent` | data2g-host didn't send it: it dropped the frame, or the burst waited 2 minutes |
| `stopped` | The plugin is being turned off |
| `no_seals` | Sent sealed, and this plugin may not seal: its manifest doesn't ask for seals, or the operator unticked May seal. Send it unsealed, or not at all |

### Why sending is held

Ragtime holds a plugin's messages, queued, while any of these is so,
and `transport` says which (`held`). Newer messages on the same path
wait behind a held one, except behind `away`: an answer still goes.

| `held` | Meaning |
| --- | --- |
| `paused` | The operator paused sending |
| `receive_only` | The dial is outside the US data segments, where Ragtime only receives |
| `swr_trip` | The SWR trip went off and the operator hasn't cleared it |
| `away` | Nobody has touched this plugin's menu, tab or window in Ragtime for 10 minutes (Budget, below). Answers to the far end still go within the budget |
| `automatic` | The station is marked automatic, and plugins don't send from one yet |
| `turned_off` | The operator turned the plugin's sending off in Settings |
| `host_down` | Ragtime isn't connected to data2g-host, or has no callsign set |

A message held for more than 2 minutes is rejected (`held`, retry
`when_ready`), so a plugin's retry logic never sees a message linger.

## The airtime budget

Ragtime keeps every plugin to a budget, counted in seconds of airtime
at the gear in use, so a slow gear costs more, as on the air. The plugin
can't get around it: it is Ragtime that keys. These are the starting
figures, which the operator may change in Settings > Plugins:

| Limit | Default |
| --- | --- |
| Airtime on D2G | 60 s in any 10 minutes |
| Bursts the operator didn't just ask for (answers, retries, acknowledgements) | 1 every 30 s |
| Operator present | 10 minutes since the operator last used the plugin's menu, tab or window; after that only answers to what the far end sent, within the limits above |
| Share of a ragchew while a file moves | at most half |
| Messages waiting | 8 |

App records share bursts with chat when they can, and an App record
costs its own bytes and its share of the burst, not a burst of its own.
`transport`'s `budget` says how many seconds are left. A message over
the budget waits (`queued`, `why: "budget"`) rather than being
rejected, unless 8 are waiting.

A plugin with its own acknowledgements and retries (Radio Arcade has
them) should pace them by `send.state`: send the next try only after
the last is `transmitted` or `rejected`, and treat `queued` as "still
trying", never as lost.

## Sealed sends

A message sent on D2G with `sealed: true` is sealed and repaired as a
sealed chat line is (PROTOCOL.md, "Seals and repair"): Ragtime numbers it
as an item, lists it in its next seal, and a station running the same
plugin that missed it asks for it, and gets it again or rebuilt from
parity. The plugin hears `send.state` `sealed` once that seal has gone,
and the far end hears the mended message as a `message` with
`repaired: true`. A station without the plugin never asks for it, and a
Ragtime from before sealed App records never asks either.

Seals cost airtime, and never little: a seal is a burst of its own
(about 12 bytes for each item it lists, more for a sealed message: 27),
and each repair round is more. So:

- Only a plugin whose manifest says `"seals": true` may seal, and the
  operator can untick May seal for it in Settings > Plugins. `hello`'s
  result and `limits` say whether it may; a sealed send that may not is
  rejected (`no_seals`).
- A seal goes a minute after this station's last item (chat, files or
  sealed messages), so a plugin that seals should batch: one message
  holding many changes is one item in the seal, not many.
- Repairs come out of the operator's repair settings (floor, gear, the
  per-round cap), not out of the plugin's budget; the message's own
  airtime counts against the budget as any message's does.
- Sealing is for state that must be whole (a board's marks, a game's
  moves, a poll's votes). A chat-like plugin should leave it off, as
  chat seals are off by default.

## Hearing: `message`

A notification for every App record with this plugin's app number that
Ragtime hears, on D2G or in a ragchew, whoever it is addressed to:

| Field | Type | Meaning |
| --- | --- | --- |
| `path` | string | `"broadcast"` or `"session"` |
| `from` | string | The sender's callsign, from the record's header |
| `to` | string, optional | The station it names, if any |
| `for_me` | boolean | True when it names this station or names none |
| `data` | string | The bytes, base64 |
| `notice` | string, optional | Its notice |
| `start` | boolean | Its sender asked for the plugin to be started |
| `sealed` | boolean, optional | True when its sender sealed it |
| `repaired` | boolean, optional | True when it came from the seal's repairs (rebuilt from parity) rather than as it was sent |
| `time` | number | When the sender made it (the header's time) |
| `heard` | number | When Ragtime heard it |
| `snr` | number, optional | The burst's S/N in dB (D2G, from a host that reports it), or the partner's last (ragchew) |
| `locator` | string, optional | The sender's locator, if Ragtime knows it |

Ragtime never reads or changes the bytes. It hands over each record once:
the same record heard twice on D2G (the same sender, sequence number,
time and bytes) is handed over the first time only.

## The link: `transport` and `limits`

`transport` is a notification Ragtime sends after `hello` and whenever
any of it changes. The request `transport.get` (no params) answers with
the same object at any time.

| Field | Type | Meaning |
| --- | --- | --- |
| `host` | string | `"up"` (connected to data2g-host, the D2G group open) or `"down"` |
| `broadcast.ready` | boolean | A message sent on D2G now would go in the next burst |
| `broadcast.held` | string, optional | Why it wouldn't: one of the `held` reasons. A message sent on D2G while a ragchew is up still goes, when the ragchew is quiet |
| `broadcast.mode` | string, optional | The Data2G mode bursts go in now, as the host's `MODES` names it |
| `session.up` | boolean | A ragchew is up |
| `session.partner` | string, optional | Its partner |
| `session.ready` | boolean | A message sent in it now would go |
| `session.held` | string, optional | Why it wouldn't |
| `budget.seconds_left` | number | Airtime this plugin may still use on D2G in the window |
| `budget.window_s` | number | The window, in seconds |

`limits` is a notification with a new `max_data` and `seals`, as
`hello`'s result gives them, when either changes.

## This station: `station`

A notification when the operator changes this station's callsign or
locator: `call` and `locator`, as in `hello`'s result.

## Ragchews: `session` and `session.request_call`

A ragchew is Ragtime's, and only the operator opens or closes one. A
plugin hears about them, and can ask the operator for one.

`session` is a notification when a ragchew starts or ends:

| Field | Type | Meaning |
| --- | --- | --- |
| `state` | string | `"started"` or `"ended"` |
| `partner` | string | The other station |
| `has_app` | boolean, optional | On `started`, once the partner's Hello has come: whether it lists this plugin's app number (PROTOCOL.md, "Hello"). Sent again with `state: "started"` when the Hello comes |
| `reason` | string, optional | On `ended`: `left` (this operator left), `left_there` (the partner left), `link_lost`, `busy`, `not_listening`, `refused`, `idle` |
| `undelivered` | array, optional | On `ended`: the ids of this plugin's messages that were `transmitted` but never `delivered` |

`session.request_call` asks the operator to call a station for a
ragchew. Params: `call`, and `why`, a short line Ragtime shows in its
prompt ("for a game of tic-tac-toe"). Ragtime shows its own Call prompt,
with Cancel the default, as a double-click on a callsign does. The result
is `{"asked": true}`, or `{"asked": false, "reason": ...}` when it can't
ask (`busy`: a ragchew is up already; `host_down`; `bad_call`). What the
operator chose shows only as a `session` notification, if the ragchew
starts.

A plugin can't leave a ragchew or keep one open.

## The callsign menu: `menu.set`, `menu.set_for`, `menu.invoked`

Each plugin has one submenu, under its name, on every callsign's
right-click menu in Ragtime: the station list, Recent work, chat lines,
roll-call Hands. Ragtime builds the menu at once, without asking the
plugin, from the items the plugin set before:

- `menu.set` (request): `items`, the items every station gets.
- `menu.set_for` (request): `call` and `items`, extra items for one
  station only, under the shared ones. An empty list removes them.

Each answers `{}`. An item is an object:

| Field | Type | Meaning |
| --- | --- | --- |
| `id` | string | The plugin's name for it, at most 32 characters |
| `label` | string | What the menu says, plain text, at most 48 characters |
| `needs` | string, optional | `"broadcast"`, `"session"` (only with the ragchew's partner, and only when the partner's Hello lists the app) or `"any"` (the default). Ragtime greys an item it can't honour |
| `check` | boolean, optional | A tick box, ticked or not |
| `items` | array, optional | A submenu, one level deep, of items without `items` |

At most 12 items at the top of a plugin's submenu and 12 in each
submenu, and items for at most 32 stations.

A click sends `menu.invoked` (notification): `item` (its `id`), `call`
(the station whose menu it was) and `from` (`stations`, `recent`,
`chat`, `hands`, or `other`). It counts as the operator using the
plugin (Budget).

A plugin that stops answering keeps its last menu, greyed, until it
answers again.

## Notes in chat: `chat.note`

A request that puts a line in the Broadcast or Session tab on this
station only, never sent: `tab` (`"broadcast"` or `"session"`), `text`
(at most 200 characters), and `call`, optional, the station it is about.
It shows under the plugin's name: "K7ABC played the centre · Tic-tac-toe".
Answers `{}`. At most one note every 2 seconds; more are dropped.

## Showing the plugin: `window.raise`

Each plugin's submenu ends with Show *name*. Ragtime shows the plugin's
first open tab, if it has one, and sends `window.raise` (notification),
so a plugin with nothing open can open its tab (Tabs, below). It counts
as the operator using the plugin.

The operator using a plugin's tab counts too. A plugin with a window of
its own may call `operator.active` (request, no params, answers `{}`)
whenever the operator uses it, so the budget's "operator present" rule
knows the operator is there.

## Tabs

A plugin shows itself in tabs of Ragtime's window, after Ragtime's own
(Broadcast, Session, Files, and Search while it is open), never in
windows of its own: it needs no window toolkit, and it looks like the
rest of Ragtime. A tab has, each part optional:

- a **toolbar** along the top, a **side** column at the right and a
  **bottom** row above the status line: standard widgets the plugin
  describes (Controls, below), made and kept by Ragtime;
- a **status** line at its foot;
- a **canvas** filling the middle, which the plugin paints (Drawing,
  below). Ragtime draws nothing on it of its own: when it needs a
  picture it asks the plugin for one, a callback, and replays the
  drawing that comes back. The mouse and keys on it go to the plugin,
  which works out what they meant.

A tab with no canvas gives its side column all the room, for a plugin
whose tab is a list. A plugin's tab has an [x] on the tab itself, as
Search's has (Ragtime's own three have none), and a middle click on the
tab closes it too: the operator closes it there, and the plugin hears
`tab.closed`. Ragtime draws its tab strip itself, the same on Linux,
Windows and the Mac, since no platform's own tabs have a close button.

### Opening one: `tab.open`, `tab.update`, `tab.close`

`tab.open` (request) opens a tab, or lays an open one out afresh:

| Field | Type | Meaning |
| --- | --- | --- |
| `tab` | string | The plugin's own id for it: 1 to 32 of letters, digits and `-_.:` |
| `title` | string | Its label on the tab, at most 80 characters |
| `toolbar`, `side`, `bottom` | lists, optional | Controls (below), 64 each at most |
| `status` | string, optional | The status line |
| `canvas` | object, optional | `background` (a colour), `layers` (a list of 1 to 8 names, painted in order, the first lowest; `["main"]` when not given), `hover` (`true` sends pointer moves with no button down), `keys` (`true` sends keys pressed on it) |
| `focus` | boolean, optional | Show it now. A new tab is shown unless `false`; an open one only when `true` |

It answers `{}`. A plugin has at most 8 tabs open. `tab.update`
(request, or notification when no answer is wanted) takes `tab` and any
of the others, and changes only those given: `"toolbar": []` empties the
toolbar, and one left out stays as it was. A control that keeps its kind,
id and options is changed in place, so what the operator is typing, a
list's scrolling and a slider being dragged are left alone. `tab.close`
(request, `tab`) closes it.

### Controls

Each control is an object with a `kind` and the fields that kind takes.
`id` names it to the plugin (64 characters at most); `label` is its
words; `tip` a tooltip; `enabled: false` greys it.

| `kind` | Fields | What the plugin hears |
| --- | --- | --- |
| `button` | `id`, `label` | `value` null |
| `choice` | `id`, `options`, `value` | Buttons in a row, the one picked down: `value` the option's `value` |
| `menu` | `id`, `label`, `items` | A button with a menu: `value` the item's `id` |
| `check` | `id`, `label`, `checked` | `value` true or false |
| `label` | `label` | Nothing: words |
| `entry` | `id`, `value`, `placeholder`, `max` (characters, 200 if not given), `live` | Enter sends the text with `what` `done`, and empties the line; with `live`, each change sends it too, with `what` `change` |
| `slider` | `id`, `lo`, `hi`, `step`, `value`, `label`, `live` | `value` the number, with `what` `done` once it rests a quarter of a second; with `live`, `change` as it moves |
| `list` | `id`, `rows`, `value`, `follow` | Rows to pick from, scrolling (2000 at most): a click sends the row's `id` with `what` `pick`, a double click with `open`. `value` is the row picked; `follow` keeps the last row in sight as rows come |
| `space` | | A small gap |
| `stretch` | | Pushes what follows to the far end of the row |

An option is `{"value", "label", "colour", "tip"}`: `colour` gives its
button a swatch, with or without words. A menu item or popup item is
`{"id", "label", "enabled", "checked"}`, `checked` true or false for a
tick box, or `{"separator": true}`; a list's row is `{"id", "label"}`.
A row of controls wraps when the tab is narrower than it.

When the operator uses a control, Ragtime sends `tab.control`
(notification): `tab`, `control` (its id), `value`, and `what` for an
entry, a slider or a list. Ragtime keeps the operator's pick in the
layout it holds, so a `choice`, a `check`, a `slider` or a `list` shows
it until the plugin lays the control out again.

### Drawing: `tab.paint`

When a layer of a canvas needs a picture (the tab is first shown, the
canvas changes size, or the plugin asked with `tab.refresh`), Ragtime
sends `tab.paint` (request): `tab`, `layer`, `width` and `height` (the
layer's size, in the units pointer events use), `scale` (screen
pixels per unit, more than 1 on a HiDPI screen) and `theme` (Light and
dark, below). The plugin answers
`{"ops": [...]}`, the drawing, and Ragtime keeps it for that layer and
replays it whenever the window repaints, until the next. Only one paint
of a layer is asked at a time: one asked for meanwhile waits for the
answer, and goes once, with the latest size. An answer slower than 5 s
is asked for again. An error answer, or ops Ragtime won't take, leaves
the layer empty and says why in Settings > Plugins.

`tab.refresh` (notification, or request) takes `tab` and `layers`, a
list of names (all of them when left out), and has those painted again.
A plugin that animates refreshes the layer that moves, and leaves the
others be: a board's marks on one layer, the stroke being drawn on the
one above.

Each op is a list, its name first. Coordinates are in the layer's
units, from its top left; numbers are JSON numbers. A colour is
`"#rgb"`, `"#rrggbb"` or `"#rrggbbaa"` (the last pair its opacity), a
theme colour's name such as `"@text"` (Light and dark, below), or
`null` for none. The same goes for a canvas's `background` and a
choice's swatches.

| Op | Draws or sets |
| --- | --- |
| `["pen", colour, width, {"dash": [on, off], "cap", "join"}]` | The outline from here on. `null` draws none. Width 1 when not given; `dash` in units, solid when not given; `cap` `round` (the default), `butt` or `square`; `join` `round` (the default), `miter` or `bevel` |
| `["brush", colour]` | The fill from here on; `null` fills nothing. Or a shading: `{"linear": [x0, y0, x1, y1], "stops": [[0, colour], ..., [1, colour]]}`, or `{"radial": [cx, cy, r], "stops": ...}`, 2 to 16 stops |
| `["font", size, {"bold", "italic", "family"}]` | Text's font: `size` in units; `family` `sans`, `serif` or `mono`, the system's own when not given |
| `["textcolour", colour]` | Text's colour |
| `["lines", [x, y, x, y, ...]]` | A line through the points, with the pen |
| `["polygon", [x, y, ...]]` | At least 3 points, filled with the brush and outlined with the pen |
| `["rect", x, y, w, h, radius]` | A box, its corners rounded by `radius` when given |
| `["ellipse", x, y, w, h]` | An ellipse in the box |
| `["text", x, y, words, anchor]` | Words at (x, y); `anchor` says which corner or side of them is there: `nw` (the default), `n`, `ne`, `w`, `c`, `e`, `sw`, `s` or `se` |
| `["image", id, x, y, w, h]` | A picture handed over with `tab.image`, scaled into the box |
| `["push"]`, `["pop"]` | Keep the pen, brush, font, text colour, transform and clip, and go back to them |
| `["translate", dx, dy]`, `["scale", sx, sy]`, `["rotate", radians]` | Move, stretch or turn what follows |
| `["clip", x, y, w, h]` | Draw only in the box, and in the clip so far |

A layer starts with a black pen 1 wide, no brush, Ragtime's own font at
14 units and black text, and its background is the canvas's (the lowest
layer) or clear (the others). A paint holds at most 200,000 ops.

`tab.image` (request) hands Ragtime a picture to draw: `image`, an id
as a tab's is, and `png`, a PNG in base64, 2 MB at most and 4096 pixels
a side; all of a plugin's pictures together are 16 MB at most. The same
id again replaces it. `tab.measure` (request) says how big words come
out: `font` (`{"size", "bold", "italic", "family"}`) and `texts`, a
list of 200 at most, answered by `{"sizes": [[width, height], ...]}`.

### Light and dark: `theme`, `theme.changed`

The operator may run Ragtime light or dark (the button at the status
bar's right, or the system's own setting), and a plugin's drawing
should sit well in either. Ragtime tells it the theme in the `hello`
answer and in every `tab.paint`, as `theme`:

| Field | Meaning |
| --- | --- |
| `dark` | `true` when the theme is dark |
| `window`, `text` | A list's or a text field's background, and its text |
| `face`, `face_text` | The tab's own background, and its labels |
| `grey` | Greyed text |
| `highlight`, `highlight_text` | A selection, and the text on it |

Each colour is `"#rrggbb"`. When the theme changes, Ragtime sends
`theme.changed` (notification) with `theme`, and asks again for every
layer painted, so a plugin that picks its colours from `theme` needs
nothing more.

Simpler still, a plugin may name a theme colour wherever it gives one:
`"@window"`, `"@text"`, `"@face"`, `"@face_text"`, `"@grey"`,
`"@highlight"` or `"@highlight_text"`. Ragtime fills in the theme's
colour as it draws, so those follow the theme at once, before the
plugin has painted again. A name Ragtime doesn't know is refused as a
bad colour is. A whiteboard keeps its white paper either way, and
draws the frame round it in `"@face"`.

### The mouse and keys: `tab.pointer`, `tab.key`

`tab.pointer` (notification) is the mouse on a canvas: `tab`, `what`
(`down`, `up`, `double`, `move`, `wheel` or `leave`), `button` (`left`,
`middle`, `right`, or `""`), `x`, `y`, `wheel` (for `wheel`, in
notches, positive away from the operator), `shift`, `ctrl` and `alt`. A
button pressed on the canvas holds the mouse until it is let go, so
`move` and `up` come even outside it. Moves come at most about 60 a
second, the latest; with no button down, only when the canvas has
`hover`, ended by `leave`.

`tab.key` (notification), when the canvas has `keys` and the keyboard:
`tab`, `key`, `text`, `shift`, `ctrl`, `alt` and `repeat` (held down).
`key` is what was typed (`a`, `A`, `7`, with `text` the same) or the
key's name: `Enter`, `Escape`, `Backspace`, `Delete`, `Tab`, `Left`,
`Right`, `Up`, `Down`, `Home`, `End`, `PageUp`, `PageDown`, `Insert`,
`Space`, `F1` to `F12`. A click on the canvas gives it the keyboard.

### Forms and popup menus: `tab.ask`, `tab.popup`

`tab.ask` (request) puts a form in a small window of Ragtime's over the
main one, and answers when the operator is done with it:
`{"values": {id: value}}` for OK, or `{"cancelled": true}`. A check's
value is true or false, the others' strings. The form isn't modal: the
operator may carry on meanwhile, and the answer may come much later.

| Field | Meaning |
| --- | --- |
| `title`, `text` | Its title, and words above the fields |
| `fields` | At most 16: `{"kind": "text", "id", "label", "value", "max"}`, `{"kind": "check", "id", "label", "checked"}`, `{"kind": "choice", "id", "label", "options", "value"}` (radio buttons), `{"kind": "note", "label"}` (greyed words). Any may have `"enabled": false`, or `"when": {"field": id, "is": value}`: enabled only while that field has that value (true or false for a check), a check unticked while it isn't |
| `ok`, `cancel` | The buttons' words, "OK" and "Cancel" if not given. `"cancel": null` leaves one button, for words alone |
| `tab` | Optional: the tab it is about, named in its title |

`tab.popup` (request) puts a menu at the mouse: `items` (as a menu
control's) and `tab`, optional. It answers `{"item": id}`, or
`{"item": null}` when the operator clicks away. At most 3 forms and
popups are up for a plugin at once; a fourth is refused. They close
when the plugin stops.

`tab.bell` (notification) is the system's beep: no, that can't be done.

## Keeping in touch and stopping

- `ping` (request, either way, no params, answers `{}`). Ragtime pings
  every 30 s; a plugin that hasn't answered in 10 s is shown as not
  answering, its menu greyed, until it answers.
- `shutdown` (request, Ragtime to the plugin, no params). The plugin
  answers `{}`, then exits. Ragtime closes the plugin's stdin after the
  answer, and ends the process if it is still there 3 s later. A plugin
  whose stdin closes without a `shutdown` exits too.

## Errors

JSON-RPC's own codes for malformed messages, and a few of Ragtime's:

| Code | Meaning |
| --- | --- |
| `-32700` | Not JSON |
| `-32600` | Not a JSON-RPC request |
| `-32601` | No such method |
| `-32602` | Bad params: a missing field, a wrong type, `data` that isn't base64 |
| `-32002` | `hello` hasn't been answered yet |
| `-32003` | An API version Ragtime doesn't speak |
| `-32004` | An app number the manifest doesn't name |

A plugin that writes something other than JSON-RPC to stdout gets one
`-32700` notice in its log and the line is dropped; ten in a minute and
Ragtime stops the plugin and says why in Settings.

## Installing

A plugin is a folder holding a `plugin.json`, in Ragtime's plugins
folder: `plugins/<id>/` under Ragtime's data folder
(`~/.local/share/ragtime` on Linux, `%APPDATA%\Ragtime` on Windows,
`~/Library/Application Support/Ragtime` on a Mac), or beside a settings
file given with `--config FILE`, as `FILE.plugins/<id>/`. Ragtime lists
each one in Settings > Plugins. A new one starts switched off.

    {
      "id": "pixel-pad",
      "name": "Pixel pad",
      "version": "1.0.0",
      "api": 1,
      "app": 61441,
      "run": ["/home/op/.local/bin/python3", "-m", "pixel_pad.ragtime"],
      "start": "when_needed",
      "uses": ["broadcast", "session", "menu"],
      "url": "https://example.org/pixel-pad"
    }

| Field | Meaning |
| --- | --- |
| `id` | The folder's name: lower-case letters, digits and `-`, at most 32 |
| `name`, `version` | For people: its name and its friendly version, `"3.0-beta"` |
| `commit` | Optional: the git commit it was built from, 4 to 40 hex digits. Install plugin... fills it in when it installs from a git checkout and plugin.json has none |
| `api` | The API version it speaks: 1 |
| `app` | Its app number (PROTOCOL.md, "App numbers") |
| `run` | The program and its arguments. A relative path is the plugin's folder's. The program runs with the plugin's folder as its working directory |
| `start` | `"with_ragtime"`, or `"when_needed"`: when its submenu is used, or a message for it asks for a start |
| `uses` | What it does, shown in Settings: `broadcast`, `session`, `menu`, `tabs` |
| `url` | Where people can get it, shown with notices on a Ragtime without it |
| `seals` | `true` if it sends some messages sealed (Sealed sends). Optional, default `false`: a sealed send from a plugin without it is refused |

Settings > Plugins' **Install plugin...** takes a plugin's `plugin.json`,
or a zip holding the plugin (at its top, or in the one folder there),
and copies the plugin's folder to `plugins/<id>/`, leaving out
`__pycache__`, `*.pyc` and `.git`. One already there with that id is
stopped and replaced; what it saved, in its data folder (below), stays.
A Python plugin (`run` starting with `python3`, `python` or `py`) with
no `ragtime_plugin` package beside its program gets the one next to its
folder or a folder further up, as in Ragtime's source, where the plugins
sit in `plugins/python/` beside the package. A plugin.json with no
`commit`, installed from a git checkout (its own `.git`, or one in a
folder above), gets the commit checked out there, read from git's own
files, so the installed copy, with no `.git` of its own, still says
what it was built from. Settings > Plugins shows each plugin as
"3.0-beta (da438c7)", the plugin's log starts with it, and Help > Save
a report lists every plugin that way. **Uninstall...** asks, stops
the plugin and removes its folder, and removes its data folder too only
when that box is ticked. Settings > Plugins also reads the plugins
folder each time it opens, so a folder put there by hand (Open the
plugins folder shows where) appears without a restart.

An installer (pip, pipx, uv) may instead put the program where it likes;
the plugin then writes its own folder and `plugin.json` with the path to
its own interpreter, so Ragtime never has to find "a Python". For the
Python plugins in Ragtime's source, `plugins/python/install.py FOLDER`
is the terminal's way: it copies the plugin as Install plugin... does
(or into `--config FILE`'s plugins folder), sets `run` to the Python
that ran it, and writes in the commit as Install plugin... does.

For working on a plugin, `ragtime --plugin FOLDER` runs the plugin in
that folder as if installed and switched on, for that run only.

Ragtime gives the plugin these in its environment: `RAGTIME_PLUGIN_API`
(`1`), `RAGTIME_PLUGIN_DIR` (its folder) and `RAGTIME_DATA_DIR` (a
folder of its own for files it keeps, created for it).

## What a plugin can't do

These live in Ragtime's code, where a plugin can't reach them:

- Talk to data2g-host, the rig, PTT or the sound card, change the gear,
  the width, the transmit level or the filter, or send a station ID or
  CW ID. Every App record carries the sender's callsign in its header,
  and every D2G burst carries it in its control codewords (Part 97,
  97.119), so a plugin sends no station-ID packets.
- Open, keep or close a ragchew.
- Hide what it sends. Its bytes are plain, and go into Ragtime's flight
  recorder with all host traffic. A game whose point is hiding
  information from the other player (a hand of cards) doesn't belong on
  the air (97.113(a)(4)).
- Send from a station marked automatic.

A plugin is still a program the operator chose to run, with the
operator's rights on the computer. Ragtime keeps it off the radio, not
out of the operator's files.

## The Python package

`plugins/python/ragtime_plugin/` is a plugin's end of this wire in
Python, with the standard library only (Python 3.8 or later), so a
plugin needs nothing installed beside it. It isn't on PyPI: copy the
folder beside the plugin (`plugins/python/install.py` does that when it
installs one), or put `plugins/python` on `PYTHONPATH`.

- `Plugin(app, name, version, max_data, commit)` says hello (with
  `commit` when given), answers pings and `shutdown`, keeps what Ragtime
  last said (`call`, `locator`, `max_data`, `seals`, `transport`,
  `partner`), and
  turns each notification into a call to the plugin's handlers.
- `FakeRagtime` is Ragtime's end in memory, for the plugin's own tests:
  no Ragtime, no radio and no process.

A whole plugin, the Hello example (`plugins/python/examples/hello/`,
app `0xF000`), is a template to start from:

    from ragtime_plugin import Plugin, menu_item

    plugin = Plugin(app=0xF000, name="Hello", version="1.0.0", max_data=32)

    @plugin.on_ready
    def ready():
        plugin.set_menu([menu_item("hello", "Say hello")])

    @plugin.on_menu
    def picked(item, call, source):
        plugin.send(b"\x01", to=call, notice="says hello")

    @plugin.on_message
    def heard(message):
        if message.for_me and message.data == b"\x01":
            plugin.note("%s says hello" % message.sender, tab=message.path, call=message.sender)

    raise SystemExit(plugin.run())

The handlers, each a decorator (several may share one event):

| Handler | Called with | When |
| --- | --- | --- |
| `on_ready` | | `hello` is answered: the plugin may send |
| `on_message` | a `Message`: `path`, `sender`, `to`, `for_me`, `data` (bytes), `notice`, `start`, `sealed`, `repaired`, `time`, `heard`, `snr`, `locator` | `message` |
| `on_transport` | a `Transport`: `host_up`, `broadcast_ready`, `broadcast_held`, `mode`, `session_up`, `partner`, `session_ready`, `session_held`, `seconds_left`, `window_s`, and `ready(path)`, `held(path)` | `transport` |
| `on_session` | `state`, `partner`, the params | `session` |
| `on_menu` | `item`, `call`, `source` | `menu.invoked` |
| `on_window_raise` | | `window.raise`: show the plugin's tab, opening it if need be |
| `on_station` | `call`, `locator` | `station` |
| `on_limits` | the new `max_data` (and `seals` has been set) | `limits` |
| `on_theme` | a `Theme`: `dark`, `window`, `text`, `face`, `face_text`, `grey`, `highlight`, `highlight_text`; also `plugin.theme` | `theme.changed` |
| `on_shutdown` | | `shutdown`, or stdin closed |
| `on_paint` | a `Canvas` (below), with the theme it was asked in as `canvas.theme` | `tab.paint`: draw on it, and the ops are the answer |
| `on_pointer` | a `Pointer`: `tab`, `what`, `button`, `x`, `y`, `wheel`, `shift`, `ctrl`, `alt` | `tab.pointer` |
| `on_key` | a `Key`: `tab`, `key`, `text`, `shift`, `ctrl`, `alt`, `repeat` | `tab.key` |
| `on_control` | `tab`, `control`, `value`, `what` | `tab.control` |
| `on_tab_closed` | `tab` | `tab.closed` |

`send(data, path="broadcast", to=None, notice=None, start=False,
on_state=None, sealed=False)` returns an `Outgoing`, whose `state` follows the
message ("sending" until Ragtime answers, then the states above), with
`why`, `held`, `reason`, `retry`, `after_s`, `time` and `made` as the last
`send.state` gave them, `gone` once it is on the air, `lost` when a
ragchew ended with it undelivered, and `done` when nothing more will
happen to it (for a sealed one, once it is `sealed`). `on_state(outgoing)`
is called at each change. `room(path,
notice)` says how many bytes of data fit with a notice. The other
requests are `set_menu(items)`, `set_menu_for(call, items)`,
`note(text, tab, call)`, `request_call(call, why, on_result)`,
`operator_active()`, `get_transport(on_result)`, and `request(method,
params, on_result, on_error)` and `notify(method, params)` for anything
else.

For tabs: `open_tab(tab, title, toolbar, side, bottom, status, canvas,
focus)`, `update_tab(tab, ...)` with the parts that change,
`close_tab(tab)`, `refresh(tab, *layers)`, `set_image(id, png)`,
`ask(title, fields, text, ok, cancel, tab, on_answer)` (`on_answer`
gets the values, or None when cancelled), `confirm(text, ok, cancel,
on_answer)` (True or False), `tell(text)`, `popup(items, tab, on_pick)`,
`measure(texts, size, bold, italic, family, on_result)` and `bell()`.
`has_tabs` says whether this Ragtime shows them, and `open_tabs` which
are open. `ragtime_plugin.ui` makes the controls, fields and items:
`ui.button`, `ui.choice` with `ui.option`, `ui.menu` with `ui.item` and
`ui.separator`, `ui.check`, `ui.label`, `ui.entry`, `ui.slider`,
`ui.rows` with `ui.row`, `ui.space`, `ui.stretch`, `ui.canvas`, and the
form's `ui.text_field`, `ui.check_field`, `ui.choice_field` and
`ui.note_field`.

`on_paint` gets a `Canvas`: `tab`, `layer`, `width`, `height` and
`pixel_ratio`, and a method for each op: `pen(colour, width, dash, cap,
join)`, `brush(fill)` (a colour, None, or `linear(...)` or
`radial(...)`), `font(size, bold, italic, family)`, `text_colour`,
`lines(points)`, `line`, `polygon`, `rect(x, y, w, h, radius)`,
`ellipse`, `circle(cx, cy, r)`, `text(x, y, words, anchor)`, `image`,
`push` and `pop` (or `with canvas.saved():`), `translate`, `scale`,
`rotate` and `clip`. Points are `[(x, y), ...]` or flat.

    from ragtime_plugin import Plugin, ui

    plugin = Plugin(app=0xF000, name="Dots", version="1.0.0")
    dots = []

    @plugin.on_window_raise
    def show():
        plugin.open_tab("dots", "Dots", toolbar=[ui.button("clear", "Clear")],
                        canvas=ui.canvas(background="#ffffff"))

    @plugin.on_paint
    def paint(canvas):
        canvas.brush("#d62728")
        canvas.pen(None)
        for x, y in dots:
            canvas.circle(x, y, 5)

    @plugin.on_pointer
    def pointer(e):
        if e.what == "down":
            dots.append((e.x, e.y))
            plugin.refresh("dots")

    @plugin.on_control
    def control(tab, control, value, what):
        if control == "clear":
            dots.clear()
            plugin.refresh("dots")

    raise SystemExit(plugin.run())

Handlers and timers run on one thread, the one in `run()`.
`after(seconds, fn)` runs `fn` later (and `cancel()`s), and
`call_soon(fn)` hands work over from another thread. The calls that ask
Ragtime for something (`send`, `request`, `notify` and the tab calls)
may be made from any thread; their answers come on the plugin's thread.
A plugin with a loop of its own calls `poll()` from it, which handles
what has come. A handler that raises is logged and the plugin carries
on. Telautograph, the whiteboard (`plugins/python/telautograph/`, app
3), is a whole plugin built this way, in tabs.

stdout is the wire, so once the plugin has started anything printed
goes to stderr, its log, instead: `print()` and `log()` both show in
Settings > Plugins.

### Testing a plugin

`FakeRagtime(call, locator)` answers as Ragtime would, rejections and
errors included. It takes the plugin's sends, moves them through
`queued` and `transmitted` (and `delivered` in a ragchew, `sealed` a
minute after a sealed one, or at `seal()`), and keeps
what the plugin did in `sent`, `notes`, `menu`, `menu_for`,
`call_requests` and `errors`, and its tabs in `tabs` (each one's layout
as last sent), `refreshed`, `images`, `bells` and `asks` (the forms and
popups up). It checks the plugin's controls and drawing as Ragtime
checks them. The test plays the operator on a tab with `paint(tab,
layer, width, height)`, which returns the ops, `pointer(tab, what, x,
y, button)`, `drag(tab, points)`, `key`, `control(tab, id, value,
what)`, `find_control`, `close_tab`, `answer_ask(values)`, `cancel_ask`
and `pick(item)`, and the air
with `invoke_menu`, `raise_window`, `hear`, `start_session`,
`end_session`, `hold` and `release`, `set_host`, `reject_next`,
`set_station`, `set_room`, `set_seals`, `set_theme(dark, **colours)`
(the operator switches light or dark; `paint` then asks in that theme),
`lose_next` (the pair misses
the next messages; a sealed one reaches it repaired at its seal), `ping`
and `shutdown`. `FakeRagtime(seals=True)` lets the plugin seal. Nothing moves by
itself: `pump()` lets both ends handle what waits, and `advance(seconds)`
moves the fake's clock, which the plugin's timers run on. `pair(a, b)`
joins two fakes as two stations: what one transmits, the other hears.

    from ragtime_plugin import FakeRagtime, pair, pump
    import hello

    a, b = FakeRagtime(call="AG7EW"), FakeRagtime(call="K7ABC")
    a.attach(hello.make_plugin())
    b.attach(hello.make_plugin())
    pair(a, b)
    pump(a)
    a.invoke_menu("hello", "K7ABC")
    pump(a)
    assert b.notes == [("broadcast", "AG7EW says hello", "AG7EW")]

The package's own tests (`plugins/python/tests/`, run by ctest) also
run Hello as a child process over a real stdin and stdout, and
`tests/PluginPythonTest.cpp` runs it against Ragtime's own end of the
wire, `plugin::Link`.

## The bench's game: tic-tac-toe

Tic-tac-toe (app 4) is the game the bench's bot plays
(`tests/TicTacToe.h`), and a worked example of bytes that fit HF. No
plugin for it comes with Ragtime: a plugin of anyone's that speaks these
bytes can play the bot. Each message is one App record whose `data` is:

| Bytes | Message |
| --- | --- |
| `1`, game (2 bytes, big-endian) | An invitation, sent with `start` and a notice ("invites K7ABC to tic-tac-toe"). The invited station plays X |
| `2`, game, cells... | Every cell played so far, in order: 0 to 8, row by row from the top left. X plays the first, the third and so on, so the invited station's answer to an invitation is its first move |
| `3`, game | No thanks, or I resign |

The inviter picks the game number. A move carries the whole game, so a
lost one is mended by the next, and a player who hears the other repeat
a move it has answered sends its answer again. The game goes in the
ragchew when one is up with the other player, else on D2G addressed to
it. A finished game says so in its last move's notice ("wins at
tic-tac-toe").

## Trying a plugin with no radio

The bench, `ragtime_fake_air` (CLAUDE.md, "The bench"), runs two fake
data2g-hosts on one shared air. Point a Ragtime at each, with a settings
file of its own, and give each the plugin:

    build/tests/ragtime_fake_air &
    build/app/ragtime --config a.conf --plugin plugins/python/examples/hello &
    build/app/ragtime --config b.conf --plugin plugins/python/examples/hello &

Set B's host to the second fake host (KISS 8110, commands 8310) in its
Settings. The two exchange App records on D2G and in ragchews as they
would on the air, with `--loss PCT` to lose some. With
`--app-bot tictactoe` the bench adds a bot station that plays
tic-tac-toe (above) against anyone who invites it, and with
`--app-bot telautograph` one that draws on Telautograph's boards.

## Coming later

These are planned as additions to version 1, so a plugin written now
keeps working: layers on Globus, Hands (roll calls for an app, with
Ragtime timing the window), and the piece the whiteboard plugin still
needs, a pick on the globe.
