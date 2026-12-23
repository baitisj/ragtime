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
  the operator.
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
    < {"jsonrpc":"2.0","id":1,"result":{"api":1,"ragtime":"1.0.0","call":"AG7EW","locator":"CN85pm","max_data":{"broadcast":224,"session":224}}}
    < {"jsonrpc":"2.0","method":"transport","params":{"host":"up","broadcast":{"ready":true,"mode":"n10-r1/2"},"session":{"up":false},"budget":{"seconds_left":60.0,"limit_s":60.0,"used_s":0.0,"window_s":600,"next_refill_s":0.0,"full_refill_s":0.0,"override_remaining_s":0.0}}}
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
| `hands` | boolean | Whether it may use Hands (Hands, below): its manifest asks for them and the operator lets it |
| `locator_override` | boolean | Whether it may set the locator reports go with (Where reports come from, below): its manifest asks and the operator lets it |
| `desk_read` | boolean | Whether it may read the station with `state.get` (Reading the station, below): its manifest asks and the operator lets it |
| `report_locator` | string | The locator PSKReporter reports go with for now, when a plugin has set one; empty when they go with `locator` |
| `tabs` | boolean | Whether this Ragtime shows plugins' tabs (Tabs, below). A Ragtime without them leaves it out |
| `cards` | boolean | Whether this Ragtime shows cards in chat (`chat.card`, below). A Ragtime without them leaves it out |
| `globus` | boolean | Whether this Ragtime takes layers, clicks, hover and menu items on Globus (Globus, below). A Ragtime without them leaves it out |
| `globus_paint` | boolean | Whether this Ragtime takes painted layers on Globus (Painted layers, below). A Ragtime without them leaves it out |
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
| `ride_s` | number, optional | On D2G and unsealed only: it may wait up to this many seconds (0 to 600) for a burst that goes anyway, and rides in it (Riding along, below). Ignored in a ragchew and when sealed. Default 0 |
| `hands` | object, optional | On D2G and unsealed only: open a Hand window after its burst, which the stations that hear it may answer (Hands, below). `delay_s`, 3 to 20 (default 5), and `channels`, 8, 20 or 40 (default all this station has). It takes 4 bytes of `max_data` and goes in a burst of its own, never riding |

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
| `queued` | It waits its turn. `why` says for what: `channel` (the next burst, or the host is busy with another station), `budget` (the plugin's airtime budget, below; `after_s` says when there is room), `throttle` (the 30 s gap between bursts nobody just asked for, below; `after_s` says when it ends), `session` (the ragchew's stream is busy with a file; the message goes in ahead of more file bytes) or `held` (sending is held: `held` says why). It may come again with another `why` |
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
| `"no"` | Not as it is: the message itself is wrong (`too_big`, `bad_to`, `bad_notice`, `bad_app`, `no_seals`, `no_hands`, `bad_hands`) |
| `"after"` | Wait `after_s` seconds, then try (`budget`, `queue_full`) |
| `"when_ready"` | Wait for a `transport` notification that says the path is ready, then try (`host_down`, `no_session`, `session_ended`, `held`, `not_sent`, `hands_unavailable`) |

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
| `no_hands` | Asked for a Hand window, and this plugin may not use Hands: its manifest doesn't ask for them, or the operator unticked May raise hands |
| `bad_hands` | Asked for a Hand window in a ragchew, sealed, or with a `delay_s` or `channels` out of range |
| `hands_unavailable` | Asked for a Hand window, and data2g-host hasn't shown it does Hands (no OK to `HAND CANCEL` and no Hand reference heard yet, or a KISS modem without extensions), or no channel could be had |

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
| Bursts nobody just asked for (retries, acknowledgements, anything sent on its own) | 1 every 30 s |
| Operator present | 10 minutes since the operator last used the plugin's menu, tab or window; after that only answers to what the far end sent, within the limits above |
| Share of a ragchew while a file moves | at most half |
| Messages waiting | 8 |

**Unrestrict airtime**, a box in each plugin's Permissions window (Settings > Plugins), off by
default, lifts the first two rows for that plugin: no airtime budget,
and no gap between bursts nobody asked for. Ticking it asks the
operator first, since such a plugin can keep the channel busy for
everyone. Its airtime is still counted, so the budget is as it would be
the moment the box is unticked. Everything else stays: the holds above
(the operator pausing, being away, the SWR trip and the rest), the wait
that leaves the far end room to answer (below), the share of a
ragchew, the 8 messages waiting, `max_data` and the station's one Hand
window. `transport`'s `budget` says `unrestricted: true`, and its
`seconds_left` is then the whole budget, so a plugin that weighs its
sends by it isn't held back.

Two kinds of send go at once, with no gap, so a game's moves flow
(Jeff, 2026-11-30): one within 10 s of the operator using the plugin
(their own move), and, while the operator is present, one within 10 s
of a message sent to this station by name (`to` our callsign, or in a
ragchew): the reply to the far end's move. Both pay their full airtime
from the budget above, as every send does. With the operator away, an
answer still goes, but no more than one burst every 30 s, so two
plugins left alone can't chatter. A game should send each move as it
is made, addressed to the other player, and not gather moves to send
later: Ragtime puts what several plugins let go at once into one burst
already.

"At once" still leaves the far end room to answer: on D2G a burst of
App records goes no sooner than 4 s after our last burst was sent
(and a random 0, 1.5 or 3 s more), as a file's pieces do, and a chat
line the operator types goes ahead of it (PROTOCOL.md, "Apps"). A
message with `hands` waits the same way. A message ready the moment the last one goes
waits those few seconds, so the other player's answer, which goes as
soon as it hears ours, never has our next burst keyed over it. Without
the wait two stations playing a game keyed together again and again:
data2g-host holds a burst while it hears a signal, but just after
transmitting it can miss the start of the far end's.

What several plugins let go at once shares one burst, and a message
with `ride_s` shares a chat line's (below); otherwise an App record
goes in a burst of its own. A message over
the budget waits (`queued`, `why: "budget"`) rather than being
rejected, unless 8 are waiting, and one waiting out the gap between
unasked bursts says `why: "throttle"`. When both hold it, `why` names
the one that ends later, and `after_s` is when it can go.

`transport`'s `budget` says how the budget stands, for a plugin that
shows it or plans its sends by it:

- `limit_s` is the whole budget (60 s), and `used_s` the airtime spent
  in the window, so `used_s` / `limit_s` fills a progress bar. Both
  count while Unrestrict airtime is ticked, so `used_s` may then pass
  `limit_s`; `seconds_left` is what may still go.
- `next_refill_s` is how long until the oldest send in the window falls
  out of it and its airtime comes back, and `full_refill_s` until the
  newest does and the whole budget is back. Both are 0 with nothing
  spent.
- `override_remaining_s` is how long sends still go with no gap: the 10 s
  after the operator used the plugin, or after a message sent to us by
  name with the operator present (above). It is 0 when the gap applies,
  and null while Unrestrict airtime is ticked, an override with no end.
  Ragtime has no timed override of the budget itself.

The three clocks are as they stood when `transport` was written, and
`transport` doesn't come again as they count down, only when what they
count to happens: a send's airtime comes back, or the override ends. A
plugin that shows them counts them down itself from when the
notification came. `transport.get` gives them as they stand now.

### Riding along

A message that need not go at once, such as Telautograph's tally,
can wait for a burst that goes anyway: `ride_s` up to 600. Until then
it is `queued` (`why: "channel"`), and goes in the burst of the next
chat line the operator sends on D2G, or with the next message another
plugin lets go, whichever comes first; if neither has come when its
time is up, it goes alone. Riding saves the burst's own cost (its
preamble and headers), not the message's: its bytes are counted
against the budget as any send's are. A rider is never held by the
30 s gap between unasked bursts, and doesn't start one.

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
(4 bytes for each item it lists, and about 20 more for each plugin
whose sealed messages it lists),
and each repair round is more. So:

- Only a plugin whose manifest says `"seals": true` may seal, and the
  operator can untick May seal in its Permissions window in Settings > Plugins. `hello`'s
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

## Hands

A plugin may ask the stations that hear a message to answer it by Hand,
all at once, in the same few seconds: Data2G's show of hands, as Request
roll call uses it (PROTOCOL.md, "Roll calls" and "Plugins' Hands"). Each
Hand carries the answering station's callsign and 32 bits of its
plugin's own. It is for questions with many short answers:

- **Finding a match** (Tyler's Radio Arcade): "who wants a game, and
  which?" A send lists the games this station wants; every station whose
  operator wants one of them raises a Hand whose value says which (a bit
  for each game, say). The asker then invites one of them by name.
- **A poll** (voting): a send carries the question and the answers;
  each station that votes raises a Hand whose value is its answer. The
  poller can ask again in rounds until a closing time, each round's
  message listing (in its own bytes) the voters already counted, so
  they stay quiet and the others have the channels.

A Hand is never a message: 32 bits is all it says, nothing in it is
sealed or repaired, and Hands in one channel at once usually all fail.
A plugin that needs more asks the station that raised its Hand, by name.

**Opening a window.** `send` with `hands` (D2G, unsealed) puts a window
in the App record: a `round` of Ragtime's own, the delay after the
burst at which the Hands go, and the channels. Ragtime arms the host
before the burst can go and sends the record in a burst of its own,
once the station's one window is free (a roll call's, a seal round's
and other plugins' come first; `queued`, `why: "channel"`, meanwhile)
and no ragchew is up, whose bursts don't stop for Hands. While another
station's window is open, one this station heard, nothing of ours goes,
so a plugin's sends wait for its end too.
The window holds the channel for its delay, the Hand and the search
either side, about `delay_s` + 12 s, and that time counts against the
plugin's airtime budget beside the burst's. A longer delay gives
plugins more time to decide; a shorter one takes less of the net's
time. Fewer channels suit a net with few stations (and a host on the
500 Hz setting has only 8).

**Answering one.** A `message` with a window has `hands`:

| Field | Type | Meaning |
| --- | --- | --- |
| `round` | number | The window's round, for `hands.raise` |
| `delay_s` | number | The Hands go this long after its burst |
| `channels` | number | The window's channels (of the WIDE ones, in a window that asks for them) |
| `can_raise` | boolean | Whether this station may answer it |
| `raise_within_s` | number, when it can | Answer within this long of `heard`, or it is too late: the delay less a second |
| `why` | string, when it can't | `no_hands` (this plugin may not use Hands) or `no_reference` (the host gave its burst no Hand reference) |

`hands.raise` (request) answers it: `from` (the window's sender),
`round` and `value`, a whole number from 0 to 4,294,967,295. Ragtime
packs the value with this station's callsign, picks its channel, and
gives the host the Hand to send `delay_s` after the burst. The result
is `{"state": "waiting", "channel": n}`, or `{"state": "refused",
"reason": ...}`:

| `reason` | Meaning |
| --- | --- |
| `no_hands` | This plugin may not use Hands |
| `no_window` | No window from that sender and round was heard |
| `raised` | This station answered that window already: one Hand a window |
| `too_late` | Past `raise_within_s` |
| `no_reference` | The host gave the burst no Hand reference, so no Hand can answer it |
| `busy` | Another Hand of this station's waits to go (a roll call's answer, a repair request, another plugin's): the host sends one at a time |
| `in_ragchew` | A ragchew is up: Hands are for the net |
| `held` | Sending is held (paused, the SWR trip, the plugin's sending off) |
| `no_callsign` | This station has no callsign set |
| `hands_unavailable`, `host` | The host has no Hand channels, or didn't take the Hand |

Then `hands.raised` (notification) says how it went: `from`, `round`,
`channel` and `state`, `sent` (it went), `dropped` (the host gave up:
the burst it answers was never heard to end) or `refused` (the host
refused it, the slot already past).

**Hands heard.** In a window of ours, each Hand heard comes as
`hands.heard` (notification):

| Field | Type | Meaning |
| --- | --- | --- |
| `id` | number | The send that opened the window |
| `round` | number | Its round |
| `from` | string, optional | The station that raised it |
| `hash` | number, optional | In place of `from`, for a callsign too long for a Hand that Ragtime hasn't heard in full: its 22-bit hash (PROTOCOL.md, "Roll calls") |
| `value` | number | The plugin's 32 bits |
| `snr` | number, optional | The S/N the host heard the Hand at |
| `channel` | number | The channel it came in |
| `late_ms` | number | How late it started, by the host's clock |

Ragtime drops a Hand in the wrong channel for its call (a false
decode), our own call's, and a second from one call: each station
counts once a window. Then `hands.end` (notification): `id`, `round`,
`heard` (how many came), `short_ms` when our own burst ran into the
window's head, and `outcome`: `done`, `no_window` (the host refused the
window, so the record went without one), `lost` (the host gave up on
it) or `not_sent`.

**Permission.** Only a plugin whose manifest says `"hands": true` may
use Hands, and the operator can untick May raise hands for it in
its Permissions window in Settings > Plugins (ticked when the manifest asks). `hello`'s result and
`limits` say whether it may.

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
| `hands` | object, optional | Its Hand window, when its sender opened one (Hands, below): `round`, `delay_s`, `channels`, `can_raise`, and `raise_within_s` when it can or `why` when it can't |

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
| `budget.limit_s` | number | The whole budget in the window, in seconds, unrestricted or not |
| `budget.used_s` | number | Airtime this plugin has spent on D2G in the window, unrestricted or not |
| `budget.window_s` | number | The window, in seconds |
| `budget.next_refill_s` | number | Seconds until the oldest send in the window falls out of it and some airtime comes back; 0 when nothing is spent |
| `budget.full_refill_s` | number | Seconds until the whole budget is back; 0 when nothing is spent |
| `budget.override_remaining_s` | number or null | Seconds sends still skip the gap between unasked bursts (The airtime budget, above); 0 when they don't, null while unrestricted |
| `budget.unrestricted` | boolean, optional | `true` while the operator has ticked Unrestrict airtime for this plugin (The airtime budget, above); missing otherwise |
| `budget.bytes_per_s` | number, optional | Bytes a second on D2G at the gear in use, from the mode's airtime: what a plugin can weigh a long send by (Telautograph answers a request by itself under 10 s of it). A burst's own cost is on top, so a short send takes longer than this says. Missing when no mode is known |

`limits` is a notification with a new `max_data`, `seals`, `hands`,
`locator_override` and `desk_read`, as `hello`'s result gives them, when
any changes.

## This station: `station`

A notification when the operator changes this station's callsign or
locator, or the locator reports go with changes: `call`, `locator` and
`report_locator`, as in `hello`'s result.

## Where reports come from: `station.report_locator`

Ragtime's PSKReporter reports (docs/PSKREPORTER.md) say where the
stations were heard: the operator's locator in Settings. A plugin that
feeds data2g-host from somewhere else, such as a remote receiver
(WebSDR), can have the reports say that receiver's locator instead:

    > {"jsonrpc":"2.0","id":9,"method":"station.report_locator","params":{"locator":"JO22ab"}}
    < {"jsonrpc":"2.0","id":9,"result":{"set":true}}

`locator` is 4 or 6 characters of a Maidenhead square, any case
(Ragtime tidies it to `JO22ab`), or `null` or `""` to go back to the
operator's own. A refusal answers `set: false` with a `reason`:
`not_allowed` (the plugin may not, below) or `bad_locator`. Every plugin
then hears `station` with the new `report_locator`.

So that a plugin can't leave Ragtime saying the wrong place, the
locator it sets:

- is only for a plugin whose plugin.json says `"locator": true`, and
  only once the operator ticks **May set the reporting locator** in its
  Permissions window in Settings > Plugins (off by default);
- lives in memory only: it is never saved, Settings > Station keeps the
  operator's own locator, and it goes when the plugin stops (or
  restarts, or is switched off), when the operator unticks the box, and
  when Ragtime closes;
- is said in the Broadcast tab when it is set and when it goes, and
  Settings > Spotting and Settings > Plugins say it while it lasts;
- changes only the reports' receiver locator, sent as the plugin gave
  it (the operator's "first four characters" box is for their own).
  Nothing on the air changes: the Hello and roll-call answers still
  carry the operator's square, as does Globus. A spot heard before a
  change goes with the locator it was heard at, and a station already
  reported from one place is news from another.

One plugin's locator at a time: the last one set is used, and a plugin
can only drop its own. A report also needs the dial (the rig's,
through rigctld or Hamlib), as every spot does.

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
roll-call Hands. The Session tab's plug button, left of Call or Leave,
opens the same submenus for the station the tab shows, at the top of
its menu; the button is there only while some plugin has a submenu for
that station. Ragtime builds the menu at once, without asking the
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
`chat`, `hands`, `session` for the Session tab's plug button,
`globus` for the globe's menu (Globus, below), or `other`). It counts as the operator using the
plugin (Budget).

A plugin that stops answering keeps its last menu, greyed, until it
answers again.

## Notes in chat: `chat.note`

A request that puts a line in the Broadcast or Session tab on this
station only, never sent: `tab` (`"broadcast"` or `"session"`), `text`
(at most 200 characters), and `call`, optional, the station it is about.
It shows under the plugin's name: "K7ABC played the centre · Tic-tac-toe".
Answers `{}`. At most one note every 2 seconds; more are dropped.

## Cards in chat: `chat.card`, `card.clicked`

A card is a note with more to it: a line in the Broadcast or Session
tab, a picture under it that the plugin draws, and up to four buttons,
the way a picture that came over the air shows under its line. A
scoreboard after a game, a little map of the board just drawn on, an
invitation with Open and No thanks. Like a note, it is on this station
only: nothing goes on the air, and it costs no airtime. A plugin that
wants every station to see something sends a message, and each
station's plugin shows its own card when it hears it.

`chat.card` (request) takes:

| Field | Type | Meaning |
| --- | --- | --- |
| `tab` | string | `"broadcast"` or `"session"` |
| `text` | string | The line, plain, at most 200 characters, shown under the plugin's name as a note's is; may be empty when there is a picture |
| `id` | string, optional | Names the card (a tab id's letters, at most 32). Needed for clicks and updates |
| `call` | string, optional | The station it is about |
| `picture` | object, optional | `width` (1 to 480) and `height` (1 to 360), in units as a canvas layer's; `ops`, the drawing, as `tab.paint`'s answer (at most 20,000 ops); `background`, a colour, the chat list's own (`"@window"`) when left out |
| `buttons` | list, optional | Up to 4 of `{"id", "label"}`: the id as a tab id, the label plain, at most 24 characters. A card with buttons needs an `id` |

A card needs text or a picture. It answers `{}`. Ragtime draws the
picture itself, at the screen's scale, in the theme of the moment
(colours like `"@text"` follow light and dark: Ragtime draws it again
when the theme changes). `["image", ...]` ops draw pictures handed over
with `tab.image`, so a plugin with a PNG of its own shows it that way.

A new card is a new line, and shares the notes' limit: at most one note
or new card every 2 seconds, more dropped. A card sent again under an
`id` already shown replaces that card where it stands, line and all,
rather than adding a line, at most every 250 ms (between those the last
one sent waits and goes). Ragtime remembers the last 64 ids; an older
one, or one whose line has scrolled out of the list, comes as a new
line. Cards, like notes, aren't kept in the chat logs, so they are gone
when Ragtime restarts.

A click on the picture of a card with an id, or on one of its buttons,
sends `card.clicked` (notification): `tab`, `id`, and `button`, the
button's id, or `""` for the picture. It counts as the operator using
the plugin, so a send in answer goes as a game's move does (The airtime
budget, above). Showing the plugin's tab is the plugin's to do, if it
wants to.

In Python (The Python package, below):

    score = plugin.card_canvas(260, 90)
    score.brush("@highlight")
    score.rect(0, 0, 260, 90, 10)
    score.text_colour("@highlight_text")
    score.font(34, bold=True)
    score.text(130, 45, "3 to 2", "c")
    plugin.card("K7ABC won game 4", id="game-4", call="K7ABC", picture=score,
                buttons=[("rematch", "Rematch"), ("open", "Open the board")])

    @plugin.on_card_clicked
    def clicked(tab, id, button):
        if button == "rematch":
            ...

## Showing the plugin: `window.raise`

Each plugin's submenu ends with Show *name*. Ragtime shows the plugin's
first open tab, if it has one, and sends `window.raise` (notification),
so a plugin with nothing open can open its tab (Tabs, below). It counts
as the operator using the plugin.

## A notice's name clicked: `notice.opened`

A notice line in the Broadcast or Session tab ends with the plugin's
name ("K7ABC asks AG7EW for the board “Net map” · Telautograph"). When
a plugin for that app is installed and switched on, the name is a link.
Clicking it shows the plugin's first open tab, if it has one, and sends
`notice.opened` (notification) with the record the notice came with, so
the plugin can open its tab on what the line is about: the board, the
game. A plugin not running is started first, and hears it once it has
said hello. It counts as the operator using the plugin.

| Field | Type | Meaning |
| --- | --- | --- |
| `path` | string | `"broadcast"` or `"session"` |
| `from` | string | Who sent it: a station, or our own callsign |
| `to` | string, optional | Who it was for |
| `notice` | string | The notice's words |
| `time` | number | The record's header time, UTC seconds; ours, when it went to the air |
| `data` | string | The record's bytes, base64, as `message` gave them (or as we sent them) |
| `ours` | bool | It was our own send's notice |

Notice lines aren't kept in the chat logs, so only those since Ragtime
started have links. A plugin that doesn't know `notice.opened` ignores
it.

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

A sash between the canvas and the side column lets the operator drag
it wider or narrower (the canvas is painted again at its new size); the
side column keeps its width as the window grows. A tab with no canvas
gives its side column all the room, for a plugin whose tab is a list. A plugin's tab has an [x] on the tab itself, as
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
| `table` | `id`, `columns`, `rows`, `value` | Rows in columns under headings (1 to 12 columns, 2000 rows at most), each column as wide as its widest cell: a click sends the row's `id` with `what` `pick`, a double click `open`, a right click `menu` (the row picked first; answer with `tab.popup` for its menu), and the Delete key `delete`. `value` is the row picked |
| `space` | | A small gap |
| `stretch` | | Pushes what follows to the far end of the row |

An option is `{"value", "label", "colour", "tip"}`: `colour` gives its
button a swatch, with or without words. A menu item or popup item is
`{"id", "label", "enabled", "checked"}`, `checked` true or false for a
tick box, or `{"separator": true}`; a list's row is `{"id", "label"}`.
A table's column is its heading's words, or `{"label", "align"}` with
`align` `"right"` for numbers; its row is `{"id", "cells"}`, a cell
(words or a number) for each column, missing ones empty.
A row of controls wraps when the tab is narrower than it.

When the operator uses a control, Ragtime sends `tab.control`
(notification): `tab`, `control` (its id), `value`, and `what` for an
entry, a slider, a list or a table. Ragtime keeps the operator's pick in the
layout it holds, so a `choice`, a `check`, a `slider`, a `list` or a `table` shows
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
control's) and `tab`, optional. Asked for on a press, it opens once the
button is let go. It answers `{"item": id}`, or
`{"item": null}` when the operator clicks away. At most 3 forms and
popups are up for a plugin at once; a fourth is refused. They close
when the plugin stops.

`tab.bell` (notification) is the system's beep: no, that can't be done.

## Globus: layers, clicks, hover and the globe's menu

A plugin may draw on Globus, the globe in the pane at the right of
Ragtime's window, hear where the operator clicks or points on it, and put items on
the menu the globe gives on a right-click. Ragtime keeps the globe: it
turns, zooms and lights it as ever, and draws what the plugin gives it
in its place on the earth. A layer of marks never sees the screen, the
spin or the zoom; everything it gives or hears is a place on the earth,
in degrees of latitude and longitude or as a Maidenhead locator. A
painted layer (below) is the one exception: the plugin paints it in
the window's pixels, frame by frame, told how the globe lies and where
the pointer is.

Nothing here goes on the air. A plugin that wants other stations to see
its marks sends what they mean in its own App records, and the plugin at
each station draws them there.

`hello`'s result has `globus: true` from a Ragtime that does this. One
without it leaves it out and refuses the methods below as unknown.

### Layers: `globus.layer`

`globus.layer` (request) draws one of the plugin's layers, or draws it
again: everything the layer held before is replaced. It answers `{}`.

| Field | Type | Meaning |
| --- | --- | --- |
| `layer` | string | The plugin's own id for it, letters, digits and `-_.:`, at most 32. A plugin may have 4 layers |
| `title` | string | The layer's name in the Globus pane's layer list, at most 32 characters |
| `marks` | array | What it draws (below). An empty list leaves the layer in the list with nothing on the globe |
| `visible` | boolean, optional | The plugin's own wish, default true. The operator's tick in the layer list wins over it |
| `clicks` | boolean, optional | Send this plugin `globus.clicked` (below), default false |

`globus.remove` (request): `layer`, and the layer goes from the globe and
the list. A plugin that stops loses its layers; one that starts again
draws them again.

A place is `{"locator": "CN85pm"}` (2, 4 or 6 characters; the middle of
the square) or `{"lat": 45.5, "lon": -122.6}` (degrees, north and east
positive). Each mark is an object with a `kind`:

| `kind` | Fields | What Ragtime draws |
| --- | --- | --- |
| `point` | `at` (a place), `label` (optional, at most 32 characters), `size` (optional, 3 to 12 pixels, default 5) | A dot, with its label beside it when there is room |
| `path` | `from`, `to` (places) | The great circle between them, the short way round |
| `line` | `points` (2 to 64 places) | Great circles from each to the next |
| `area` | `points` (3 to 64 places) | The polygon they bound (the side of its edge round the middle of its points), its edges great circles |
| `ring` | `at` (a place), `km` (1 to 20,000) | Every point that far from `at`: a circle on the earth. Wider than 10,000 km, half the world, it is drawn without its fill |
| `square` | `locator` (2, 4 or 6 characters) | The grid square's outline, filled |

Any mark may also have:

| Field | Meaning |
| --- | --- |
| `id` | The plugin's name for it, at most 32 characters: a click on it comes back with it |
| `colour` | `"#rrggbb"` or a theme colour (`"@highlight"`, Light and dark, above). Default `"@highlight"` |
| `fill` | For `area`, `square` and `ring`: a fill colour, drawn a quarter opaque. Default none |
| `width` | A line's width, 1 to 4 pixels, default 1.5 |
| `dash` | `true` for a dashed line |
| `tip` | Words shown over the pointer while it rests on the mark, at most 80 characters |

At most 500 marks for all of a plugin's layers, and at most 2,000
places in them. A mark with a place that isn't one, or with fields out
of range, refuses the whole request (`-32602`, saying which), and the
layer stays as it was.

Ragtime draws the plugin layers over the land and the sunlight and
under its own marks: the station dots, the picked path and the Recent
work blink stay on top, so a plugin can't hide what Ragtime shows. What
lies behind the globe is hidden, and a line or area that goes over the
edge is cut there.

Where marks overlap, the last drawn is on top: a later layer's over an
earlier one's, a later mark's over an earlier one's in the same layer.
A click or a hover names the plugin's topmost mark with an `id` under
the pointer.

**The layer list.** The globe's menu (below) has Layers, every plugin
layer with its plugin's name and a tick, so the operator decides what
shows. The operator's tick wins over the plugin's `visible`, and lasts
across restarts.

### Painted layers: `globus.paint`

A painted layer holds no marks: the plugin paints it itself, frame by
frame, with the drawing ops tabs use (Drawing, above), in the globe
pane's pixels. It is for what moves on its own or must follow the globe
as it turns: weather, aurora, lights, snow. Snow Globus
(`plugins/python/snow_globus/`) is one.

It is drawn with `globus.layer`, with `paint` in place of `marks`:

| Field | Type | Meaning |
| --- | --- | --- |
| `paint` | object | `fps`: frames a second, a whole number from 1 to 30, default 20. `above`: `true` to draw it over Ragtime's own marks (the station dots, the picked path, the Recent work blink), as a sky; else, the default, it goes where marks go, over the land and the sunlight and under them |

`marks` is then left out, or empty. The rest (`layer`, `title`,
`visible`, `clicks`) is as for marks, and a painted layer counts among
the plugin's 4. It is in the layer list with the others, and while the
operator has it unticked, or the Globus pane is hidden, or the window is
down in the task bar, no frames are asked for.

While it shows, Ragtime asks `globus.paint` (request) `fps` times a
second, and again whenever the globe has moved since the last frame (a
drag, a roll, a zoom or a resize, at up to 50 frames a second), so a
frame always fits the globe it is drawn on. Only one frame of a layer is
asked at a time: while one is out, the next waits, and one not answered
in 5 s is asked again. When the globe has moved, Ragtime draws it once
the frames asked for its new place are back. The params:

| Field | Type | Meaning |
| --- | --- | --- |
| `layer` | string | Which layer |
| `width`, `height` | number | The pane's size in pixels. The globe is centred in it |
| `scale` | number | Screen pixels a pixel, more than 1 on a HiDPI screen |
| `radius` | number | The globe's radius in pixels |
| `right`, `up`, `out` | array | Each 3 numbers: the earth directions that point right, up and out of the screen. An earth direction is x towards 0 N 0 E, y towards 0 N 90 E, z towards the North Pole; a place at (x, y, z) is drawn at `width/2 + radius * (right . p)`, `height/2 - radius * (up . p)`, on the near side when `out . p` is positive |
| `sun` | object | `lat`, `lon`: where the sun is overhead, as Ragtime lights the globe |
| `pointer` | object, optional | `x`, `y`: the pointer, in pixels, while it is over the pane |
| `held` | boolean | The globe is held by the mouse, being dragged round |
| `ms` | number | When, in milliseconds by a clock that only goes forward: the time between two frames is the difference |
| `theme` | object | As `tab.paint` has it |

The plugin answers `{"ops": [...]}`, at most 20,000 ops. Ragtime keeps
it and replays it whenever the globe is drawn, until the next. A plugin
works out how the globe spins from one frame's `right`, `up` and `out`
to the next, and how the pointer moves from its `pointer`. An error
answer, or ops Ragtime won't take, leaves the layer empty for that frame
and says why in Settings > Plugins.

### Clicks: `globus.listen`, `globus.clicked`

A left click anywhere on the globe goes to each plugin listening, on a
mark or not. A plugin listens while it has a layer with `clicks: true`,
or after `globus.listen` (request) with `on: true` (and stops with
`on: false`). A plugin that only draws hears nothing.

| Field | Type | Meaning |
| --- | --- | --- |
| `on` | boolean | Hear clicks (`globus.clicked`) |
| `hover` | boolean, optional | Hear the pointer too (`globus.hover`, below), default false |

`globus.clicked` (notification):

| Field | Type | Meaning |
| --- | --- | --- |
| `lat`, `lon` | number | Where on the earth, in degrees, to 0.01 |
| `locator` | string | The 6-character square there |
| `shift`, `ctrl`, `alt` | boolean | The keys held |
| `mark` | object, optional | `layer` and `id` of the plugin's own mark under the pointer (the topmost, when several), when it has an `id` |
| `station` | string, optional | A station Ragtime shows there (its dot under the pointer) |

Only a click counts: a press and release with the globe not turned
between them. A drag turns the globe and sends nothing, a double-click
zooms as before and sends nothing more, and a click off the disc, in
space, sends nothing. Every plugin listening hears the same click. It
counts as the operator using the plugin (Budget).

### Hover: `globus.hover`

A plugin that asked with `globus.listen`'s `hover: true` hears where the
pointer rests on the globe, on a mark or not, while the Globus pane is
shown. `globus.hover` (notification) has the fields `globus.clicked`
has but the keys (`lat`, `lon`, `locator`, `mark`, `station`), or
`off: true` and nothing else when the pointer leaves the disc or the
pane.

It comes when something under the pointer changes, not with every
movement: the pointer into another 6-character square, or onto or off
a mark or a station's dot. At most 10 a second; when they come faster
the latest wins, so the place the pointer stopped at is always sent.
While the globe is dragged round nothing is sent, and when the drag
ends the place now under the pointer is. Hover doesn't count as the
operator using the plugin (Budget): moving the mouse across the window
isn't asking for anything.

A plugin may answer a hover by drawing a layer again, to light up a
region or show a path from here to there; Ragtime draws it as soon as
it comes, so keep such a layer small. A mark's `tip` needs no hover:
Ragtime shows it by itself over the pointer, with no round trip, as it
shows the locator under the pointer in the globe's corner.

### The globe's menu

A right-click on the globe opens its menu, Ragtime's own, as the
callsign menus are:

- At the top, greyed, the square under the pointer and its distance
  from this station: "CN85pm · 1,240 km".
- Ragtime's items: Copy locator, Centre here, and Layers (the layer
  list, above) while plugins have layers. With a station's dot under
  the pointer, a submenu under its callsign holds that station's
  callsign menu (Call, `@` message, its paths, its plugin submenus,
  which send `from: "globus"`), as in the station list.
- Then each plugin's submenu, under its name, for each plugin that gave
  the globe items.

A plugin gives the globe's menu its items with `menu.set_globus`
(request): `items`, as `menu.set`'s (The callsign menu, above), with one
more `needs` value, `"station"`, greyed unless a station's dot is under
the pointer. An empty list removes the submenu. At most 12 items, and
12 in each submenu.

A pick sends `menu.invoked` with `from: "globus"`, the `item`, and the
place: `lat`, `lon` and `locator` as `globus.clicked` gives them, `call`
when a station is under the pointer (else empty), and `mark` when the
right-click was on one of the plugin's own marks with an `id`. A
right-click sends no `globus.clicked`.

### In the Python package

`globus_layer(layer, title, marks, visible=True, clicks=False)`,
`globus_painted_layer(layer, title, fps=20, above=False, visible=True)`,
`globus_remove(layer)`, `globus_listen(on=True, hover=False)` and
`set_globus_menu(items)`; `on_globus_click(click)` gets a `GlobusClick`
(`lat`, `lon`, `locator`, `shift`, `ctrl`, `alt`, `mark`, `station`),
`on_globus_hover(hover)` a `GlobusHover` (the same but the keys, and
`off`), `on_globus_paint(sky)` a painted layer's frame on a
`globus.GlobusCanvas` (a `Canvas` with the frame's fields and `cx`,
`cy`; `to_view(v)` and `to_earth(w)` between earth directions and the
screen's axes, `project(v, alt)` an earth direction alt radii from the
earth's middle in pixels, `on_screen(w)` a point in the screen's axes in
pixels, and `shows(x, y, z)`: whether such a point is in sight, in front
of the globe or out past its rim), and `on_globus_menu(item, click)` a pick on the globe's menu
with where it was opened (with no such handler, `on_menu` hears it,
its `source` `"globus"`). `ragtime_plugin.globus` makes the marks
(`point(at, label)`, `path(a, b)`, `line(points)`, `area(points)`,
`ring(at, km)`, `square(locator)`, each with `id`, `colour`, `fill`,
`width`, `dash` and `tip`) and the places (`place("CN85pm")`,
`place(45.5, -122.6)`, or a locator or a (lat, lon) pair wherever a
place goes); `locator_of(lat, lon)` is Ragtime's square for a place,
and `vector(lat, lon)` and `latlon(v)` go between a place and its
earth direction. `FakeRagtime` keeps the layers as Ragtime would
(`globus_layers`), checks them as Ragtime does, and plays the operator
with `globus_click(lat, lon)`, `globus_hover(lat, lon)`,
`globus_hover_off()` and `globus_menu(item, lat, lon)`, and asks for a
painted layer's frame with `globus_paint(layer, width, height, radius,
right, up, out, sun, pointer, held, ms)`, answering its ops checked.

## Keeping in touch and stopping

- `ping` (request, either way, no params, answers `{}`). Ragtime pings
  every 30 s; a plugin that hasn't answered in 10 s is shown as not
  answering, its menu greyed, until it answers.
- `shutdown` (request, Ragtime to the plugin, no params). The plugin
  answers `{}`, then exits. Ragtime closes the plugin's stdin after the
  answer, and ends the process if it is still there 3 s later. A plugin
  whose stdin closes without a `shutdown` exits too.

## Reading the station: `state.get`

A plugin may read what the station shows, the way the operator sees it
in the window: the dial, the gear, whether sending is paused, the
ragchew and the stations heard. It only reads: nothing here changes the
frequency, the gear, Pause or anything else.

    > {"jsonrpc":"2.0","id":11,"method":"state.get","params":{"sections":["rig","gear"]}}
    < {"jsonrpc":"2.0","id":11,"result":{"rig":{"dial_hz":7110000,"band":"40 m","receive_only":false, ...},"gear":{"auto":true,"mode":"cpm-4","name":"E2C", ...}}}

`sections` names the parts wanted, in any order; leave it out for all of
them. A name that isn't one of these gets `-32602`.

| Section | Holds |
| --- | --- |
| `station` | `call` and `locator`: the operator's own, as `hello` gives them |
| `link` | `ready` (D2G's group is open), `transmitting`, `busy` (the channel is busy), `paused` (Pause sending), `narrow` (500 Hz modes only), `mode` (the Data2G mode heard or sent last) |
| `rig` | `dial_hz` (null while the dial isn't read), `band`, `receive_only` and `receive_only_why`, `swr_tripped`, `swr` (the last burst's peak, or null), `auto_alc`, `tx_level_db` (or null), `has_tuner`. `rig` itself is null on a Ragtime with no rig |
| `gear` | `auto`, `mode` (Data2G's name), `name` (the short name, `"E2C"`), `bps`, `path_snr_db` (or null) and `snr_from` (whose reports set it) |
| `stations` | A list, newest first: `call`, `heard_s` (Unix seconds), `snr_db` (or null), `locator`, `dial_hz` and `band` where the dial was read when it was heard |
| `ragchew` | `active`, `peer` and `status`, the line the Session tab shows |

Names are snake_case and times Unix seconds, as everywhere in this API.
Ask again for news: nothing is pushed.

Only a plugin whose plugin.json says `"desk": "read"` may read the
station, and only once the operator ticks **May read the station** in
its Permissions window (off by default). Otherwise it gets `-32005`,
whose message says which. `hello`'s result and `limits` say whether it
may (`desk_read`).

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
| `-32005` | Not allowed: its manifest doesn't ask, or the operator hasn't ticked it (`state.get`) |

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
| `uses` | What it does, shown in Settings: `broadcast`, `session`, `menu`, `tabs`, `globus` |
| `url` | Where people can get it, shown with notices on a Ragtime without it |
| `seals` | `true` if it sends some messages sealed (Sealed sends). Optional, default `false`: a sealed send from a plugin without it is refused |
| `hands` | `true` if it opens or answers Hand windows (Hands). Optional, default `false`: a window or a Hand from a plugin without it is refused |
| `locator` | `true` if it sets the locator reports go with (Where reports come from). Optional, default `false`: a plugin without it is refused |
| `desk` | `"read"` if it reads the station with `state.get` (Reading the station). Optional: a plugin without it is refused. No other value is taken |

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
  last said (`call`, `locator`, `max_data`, `seals`, `hands`,
  `transport`, `partner`), and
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
| `on_message` | a `Message`: `path`, `sender`, `to`, `for_me`, `data` (bytes), `notice`, `start`, `sealed`, `repaired`, `time`, `heard`, `snr`, `locator`, and `hands`, a `HandsWindow` (`round`, `delay_s`, `channels`, `can_raise`, `raise_within_s`, `why`) or None | `message` |
| `on_transport` | a `Transport`: `host_up`, `broadcast_ready`, `broadcast_held`, `mode`, `session_up`, `partner`, `session_ready`, `session_held`, `seconds_left`, `limit_s`, `used_s`, `window_s`, `bytes_per_s`, `unrestricted`, `next_refill_s`, `full_refill_s`, `override_remaining_s` (each None from a Ragtime without it), and `ready(path)`, `held(path)` | `transport` |
| `on_session` | `state`, `partner`, the params | `session` |
| `on_menu` | `item`, `call`, `source` | `menu.invoked` |
| `on_window_raise` | | `window.raise`: show the plugin's tab, opening it if need be |
| `on_notice_opened` | a `Message` as `on_message` gives, with `ours` | `notice.opened`: show what the notice is about |
| `on_card_clicked` | `tab`, `id`, `button` (`""` for the picture) | `card.clicked` |
| `on_station` | `call`, `locator` (and `report_locator` has been set) | `station` |
| `on_limits` | the new `max_data` (and `seals`, `hands`, `locator_override` and `desk_read` have been set) | `limits` |
| `on_hand` | a `Hand`: `sender` (None when only `hash` came), `hash`, `value`, `snr`, `channel`, `late_ms`, `round`, and `outgoing`, the send whose window it was | `hands.heard` |
| `on_hands_end` | the `Outgoing` whose window ended, with `hands_outcome`, `hands_heard` and `hands_short_ms` | `hands.end` |
| `on_hand_raised` | a `RaisedHand` (below), once it is done | `hands.raised`, or a refusal |
| `on_theme` | a `Theme`: `dark`, `window`, `text`, `face`, `face_text`, `grey`, `highlight`, `highlight_text`; also `plugin.theme` | `theme.changed` |
| `on_shutdown` | | `shutdown`, or stdin closed |
| `on_paint` | a `Canvas` (below), with the theme it was asked in as `canvas.theme` | `tab.paint`: draw on it, and the ops are the answer |
| `on_pointer` | a `Pointer`: `tab`, `what`, `button`, `x`, `y`, `wheel`, `shift`, `ctrl`, `alt` | `tab.pointer` |
| `on_key` | a `Key`: `tab`, `key`, `text`, `shift`, `ctrl`, `alt`, `repeat` | `tab.key` |
| `on_control` | `tab`, `control`, `value`, `what` | `tab.control` |
| `on_tab_closed` | `tab` | `tab.closed` |

`send(data, path="broadcast", to=None, notice=None, start=False,
on_state=None, sealed=False, ride_s=0, hands=None, on_hand=None,
on_hands_end=None)` returns an `Outgoing`, whose `state` follows the
message ("sending" until Ragtime answers, then the states above), with
`why`, `held`, `reason`, `retry`, `after_s`, `time` and `made` as the last
`send.state` gave them, `gone` once it is on the air, `lost` when a
ragchew ended with it undelivered, and `done` when nothing more will
happen to it (for a sealed one, once it is `sealed`). `on_state(outgoing)`
is called at each change. `hands=True`, or `{"delay_s": ..., "channels":
...}`, opens a Hand window after it: `on_hand(hand)` gets each Hand heard
in it (as `on_hand` handlers do), and `on_hands_end(outgoing)` its end;
the `Outgoing` keeps `round`, `hands_heard` and `hands_outcome`.
`raise_hand(message, value, on_state=None)` answers a heard message's
window (or `raise_hand(sender, value, round=n)`), and returns a
`RaisedHand`: `sender`, `round`, `value`, `state` ("asking", "waiting",
then "sent", "dropped" or "refused"), `channel`, `reason` and `done`,
with `on_state(raised)` at each change. `room(path, notice, hands)` says
how many bytes of data fit with a notice (and a window). The other
requests are `set_menu(items)`, `set_menu_for(call, items)`,
`note(text, tab, call)`, `card(text, tab, id, call, picture,
background, buttons)` (`picture` a `Canvas` from `card_canvas(width,
height)`, drawn on as `on_paint`'s is; `buttons` a list of `(id,
label)`; `has_cards` says whether this Ragtime shows them),
`request_call(call, why, on_result)`,
`set_report_locator(locator, on_result)` (None for the operator's own;
`on_result` gets `(set, reason)`), `get_state(sections, on_result,
on_error)` (a dict of the sections; `on_error` gets `-32005` until the
operator lets it), `operator_active()`, `get_transport(on_result)`, and `request(method,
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
`ui.rows` with `ui.row`, `ui.table` with `ui.column` and `ui.cells`, `ui.space`, `ui.stretch`, `ui.canvas`, and the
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
what the plugin did in `sent`, `notes`, `cards` (the `chat.card` params
as shown, one sent again under its id in place of the last; `card(id)`
finds one), `menu`, `menu_for`,
`call_requests` and `errors`, and its tabs in `tabs` (each one's layout
as last sent), `refreshed`, `images`, `bells` and `asks` (the forms and
popups up). It checks the plugin's controls and drawing as Ragtime
checks them. The test plays the operator on a tab with `paint(tab,
layer, width, height)`, which returns the ops, `pointer(tab, what, x,
y, button)`, `drag(tab, points)`, `key`, `control(tab, id, value,
what)`, `find_control`, `close_tab`, `answer_ask(values)`, `cancel_ask`
and `pick(item)`, and the air
with `invoke_menu`, `raise_window`, `click_card(id, button)` (`""`,
the default, for the picture), `open_notice(data, sender, notice,
to, path, time, ours)`, `hear`, `start_session`,
`end_session`, `hold` and `release`, `set_host`, `reject_next`,
`wait_next(why, after_s)` (the next send is told `queued` for `budget`
or `throttle` first), `set_budget(**fields)` (`transport`'s budget
fields, such as `used_s` or `next_refill_s`),
`set_station`, `set_room`, `set_seals`, `set_gear(bytes_per_s)` (the
gear changes: `budget.bytes_per_s`, 20 at first), `set_theme(dark,
**colours)` (the operator switches light or dark; `paint` then asks in
that theme), `chat_line()` (the operator sends a chat line on D2G, and
what waits to ride along goes with it; a rider whose time is up goes
alone), `lose_next` (the pair misses
the next messages; a sealed one reaches it repaired at its seal), `ping`
and `shutdown`. `FakeRagtime(seals=True)` lets the plugin seal.
`FakeRagtime(locator_override=True)` lets it set the locator reports go
with (`set_locator_override`; `report_locator` is what it set),
`FakeRagtime(desk_read=True, desk={...})` lets it read the station from
the sections given (`set_desk_read`), and
`FakeRagtime(unrestricted=True)` plays Unrestrict airtime ticked
(`set_unrestricted`). `FakeRagtime(hands=True)` lets it use Hands (`set_hands`; `hands_here=False`
plays a host without them): a window goes alone, one at a time, and
ends `delay_s` + 11.76 s after its burst or at `end_window(outcome)`; a
paired fake hears it, and a Hand its plugin raises goes `delay_s` after
the burst and comes to ours in the window. `hand(sender, value, snr,
hash)` plays a third station's Hand in our open window, `hear(...,
hands={"round", "delay_s", "channels"})` a third station's window,
`drop_hand()` the host giving up on our Hand, and `raised` lists the
Hands of ours that went. Nothing moves by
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
