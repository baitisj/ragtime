# Android: Raggety

Raggety, Ragtime for Android, is a phone app in Kotlin and Compose over the same
C++ engines as the desktop: the protocol, the logs, the station list,
seals and the gearshift are shared, and only the screen is new. It needs
Android 8 or later and an ARM64 phone.

Like the desktop it talks to a separately running Data2G modem and
neither bundles nor starts one. The modem is a `data2g-host` on the
network, or Data2G's own Android TNC, a separate app on the same phone.
Or it sits at a desktop Ragtime on the same network and uses that
station's engines, modem and radio ([the desktop seat](#the-desktop-seat)).

Building and testing are in [android/README.md](../android/README.md).

## What it does

- Broadcast on D2G, with `@CALL` and acknowledgements, and a ragchew with
  one station, started with Call and ended with Leave.
- Session files and broadcast files up to 300 KB, with seals and repair.
- Inline pictures, received and sent, from the photo picker or the
  camera, in JPEG 2000 or Cool-chic.
- The gearshift, where the modem gives thresholds.
- Request roll call.
- Notifications of calls, `@` lines, ragchew lines and file offers while
  the app is out of sight.
- Reading the net aloud, each station in a voice of its own, and
  dictation into the message line.
- Voice messages, recorded, sent and played, coded with sotto.
- Demo mode: simulated stations, to try it with no modem.
- The desktop seat: a second screen for a desktop Ragtime at the shack,
  over the LAN.

Not yet: a voice clip playing while it arrives (it plays once whole),
reactions, editing a
line already sent, refusing a call, the dial and rig control, the Ear,
Globus and Recent work. The app's Hello says what it takes (text,
status, seals, pings and files), so other stations send it nothing it
cannot show.

What each build brought is in
[ANDROID_RELEASE_NOTES.md](ANDROID_RELEASE_NOTES.md), which About shows.

## The four views

- **Stations:** the stations heard on the net, with where they are, how
  strongly they come in and whether they are free. Call station and
  Request roll call are here, and the way back to the current ragchew.
- **Conversations:** Broadcast and the active ragchew, with their history,
  the entry line, pictures and files, and Leave.
- **Field desk:** the same conversation in a denser layout, with the
  mode, the channel's state, the gear and the bandwidth always in sight.
- **Files:** transfers under way, repairs, kept parts and finished files.

The views share one connection, one ragchew, the same history and
transfers, and a draft per conversation. Switching views never connects,
calls, leaves or transmits. Broadcast and the ragchew keep separate
drafts, so text cannot change where it is going by a switch of threads.
Calling another station needs the current ragchew ended first.

The **Ragchewing with CALL** cell in Stations opens that ragchew in
Conversations, and Back returns to Stations without leaving it. A red TX
badge in the top bar follows the modem's PTT reports in every view; its
place is always kept, so the bar never changes height. Settings is
reached from every view.

## Connecting to Data2G

Settings has the callsign and locator first, then the modem's address
and its KISS and command ports, with Connect and Disconnect under them
(session data uses the command port + 1). The **localhost** button fills
in 127.0.0.1, 8100 and 8300, for a Data2G TNC on the same phone. See
[the Data2G interface](DATA2G.md) for the connection itself.

Connect starts a foreground service with an ongoing notification, which
opens Ragtime or disconnects. The connection, the engines and any
ragchew belong to that service, not to the screen: rotating, switching
apps or closing the window does not disconnect. If the modem goes away
Ragtime retries by itself. A partial wake lock is held while connected.
Android 13 and later ask for the notification permission after the first
Connect; refused, the service still runs.

Disconnect first leaves any ragchew at the modem, as the desktop does on
quit: closing the sockets alone would leave the modem's link up and the
next call refused. A process that Android kills cannot do that; started
again, Ragtime waits for Connect and never calls the partner back by
itself.

## The desktop seat

The phone can be a second screen for a desktop Ragtime: the desktop
keeps the engines, data2g-host, the radio and the history, and Raggety
shows that station's snapshot and sends its actions over the LAN. It is
off by default on the desktop.

**On the desktop.** Settings > Station > Phones has "Let phones sit at
this station" and the TCP port, 8340 by default. Phones... (also View >
Phones...) shows the pairing code, six digits, and the phones paired,
with Forget. Pairing works only while that window is open, and the code
changes after each phone pairs; five wrong codes close pairing until
the window is opened again. While the seat is on, the desktop answers
mDNS for `_ragtime._tcp` (`client::Mdns`, a small responder in
`app/src/SeatServer`), so a phone finds it with no address typed. A
desktop with no network address to give, or one whose UDP port 5353 is
taken, says so in Phones..., and the address is typed instead. Up to four
phones sit at once.

**On the phone.** Settings has "Data2G modem" and "A Ragtime on a
computer". The second lists the computers found on the network (Android's
`NsdManager`, `DeskFinder.kt`), or takes an address and port, and the code
the first time. After that the phone keeps a token for that computer and
comes back without one; Forget, or the desktop forgetting the phone, asks
for a code again. The station's callsign is the desktop's. Disconnecting
leaves the desktop's ragchew alone: it is the desktop's.

**What goes where.** Everything the screen shows comes from the desktop's
snapshot, the same JSON a phone's own engines give (`client::snapshot`,
shared by `client::Station` and the desktop's `MainFrame`). A file, a
picture or a voice clip made on the phone (the picture coded on the phone,
JPEG 2000 or Cool-chic, the clip coded with sotto) is uploaded first, to
the desktop's `seat-uploads` folder, and sent from there; a picture,
voice clip or file the desktop has comes back by its path when the phone
shows, plays or saves it. Files the desktop receives go to its own
received folder.

**The desk.** What a seat may do is `client::Desk`, which `MainFrame` is:
the snapshot, the actions, a picture's bytes as they come, and the folder
uploads go to. Its actions are Raggety's (`broadcast`, `session`, `call`,
`leave`, `abort`, `pause`, `narrow`, `checkin`, the `gear` ones, the file
ones and the uploads' sends), done as the window's own buttons do them
but with no box asking: whoever acts is at the desk. A desktop has a rig,
so it adds four: `qsy` (the dial in Hz, tuned as a hot frequency is,
never while transmitting; with Settings > Station's QSY offer on, a QSY
goes on the old frequency first and the rig tunes once it has gone, as
PROTOCOL.md's "Status" has it), `atu-tune` (the rig's antenna tuner, as the
Tune button by the Ear starts it), `auto-alc` (`true` or `false`, as the
connection bar's box) and `clear-trip` (Settings > Clear the SWR trip,
with no question). Its snapshot adds `rig`: `dial` (Hz, 0 when not read)
and `band`, `canTune`, `hasTuner` and `tunerRefusal` (why `atu-tune`
won't go now, or ""), `receiveOnly` and `receiveOnlyWhy`, `swrTripped`
and `swrTrip`, `swr` (the last burst's peak, or null), `autoAlc` and
`txLevel` (data2g-host's TXPOWER in dB, or null). Raggety on its own has
no `rig`. A `checkin` while receive only waits Queued, as Request roll
call does. Seated at a desktop whose rig has a tuner, the Field desk shows
Antenna tuner with Tune (`atu-tune`), greyed with the reason while the
desktop won't start it, and while the desktop's SWR trip holds sending,
SWR trip with the reason and Clear (`clear-trip`), which asks first on the
phone, as the desktop's menu does (`Rig.kt` reads the member).

**The wire** (`client::Wire` in core, `SeatWire.kt` on the phone). TCP,
one JSON object a line, UTF-8:

| From | Message | What |
|---|---|---|
| desktop | `hello` | `seat` (1), `program`, `call`, `nonce` (32 hex), `pairing` |
| phone | `pair` | `name`, `nonce`, `proof` = HMAC(code, `pair|`server nonce`|`phone nonce) |
| phone | `resume` | `id`, `nonce`, `proof` = HMAC(token, `resume|`server nonce`|`phone nonce) |
| desktop | `welcome` | `id`, `proof` = HMAC(token, `server|`phone nonce`|`server nonce) |
| desktop | `refused` | `why`, and `reason`: `not-paired` (forget the token and pair again), `wrong-code`, `pairing-closed` or `protocol`; the connection then closes |
| desktop | `snap` | `rev`, and `whole` with `snapshot`, or `base` (the last `rev`) with `changed`, the snapshot's top-level members that changed |
| phone | `resync` | a `snap` that didn't follow on: the whole snapshot again (asked once; parts are let go until it comes) |
| phone | `act` | `id`, `name`, `value`: an action as Raggety names them |
| desktop | `done` | `id`, `ok`, `error`, after the `snap` showing what the action did |
| phone | `get` | `id`, `key` (`s:ID`, `b:ID` or `p:PATH`), `from` |
| desktop | `bytes` | `id`, `total`, `from`, `data` (base64, 48 KB a chunk), `last`, or `error` |
| phone | `put` | `id`, `name`, `size`, `from`, `data`, `last`: an upload, 300 KB at most |
| desktop | `put-done` | `id`, `ok`, `error`, `path` (on the desktop) |
| either | `ping`, `pong`, `bye` | a ping after 15 s quiet; 45 s of silence ends it |

HMAC is HMAC-SHA256 in lower-case hex, keyed with the code's digits or
the token's hex as text. On pairing both ends derive the token as
HMAC(code, `token|`server nonce`|`phone nonce); neither the code nor the
token crosses the wire, and the desktop's proof shows the phone it knew
the code too. A phone refuses a desktop whose `seat` isn't its own. The
desktop sends the snapshot at most four times a second, only when it
changed, and whole when a member has gone. It lets a phone go that
hasn't paired or resumed 10 s after connecting, sends a line over 1 MB,
or is forgotten in Phones... while seated; an upload refused at its
first chunk is answered once. It serves a `p:` path only if a snapshot
it sent that phone named it, and sends a file on a phone's say-so only
from its upload folder.

Nothing is encrypted, which keeps to the spirit of the rule against
encrypting on the air and is fine on a home network. It also means that
someone recording the pairing exchange could try the million codes
against it and learn the token: pair on a network you trust, and Forget
a phone you no longer use.

**The bench.** `build/tests/ragtime_seat_probe` is a phone without a
phone: `--find` asks mDNS, `--code` pairs, `--id` and `--token` come
back, `--say` and `--send-file` act. Point it at a desktop Ragtime on
`ragtime_fake_air` with the seat on (`[Seat] On=1` in its `--config`
file). `ragtime_client_seat_test` (ctest) runs the wire with a Station as
the desk.

## How it is built

- **The station.** Core's `client::Station` (`core/src/client/`) holds the engines
  (`HostLink`, `BroadcastChat`, `SessionChat`, `Seals`, `BroadcastFiles`,
  `FileTraffic`, `Stations` and the gearshift) and is socket-free, as
  they are. It takes the bytes that came from the modem and gives back
  the bytes to send, hands the screen one JSON snapshot of everything it
  shows, and takes what the operator does as short strings.
- **JNI.** `android/app/src/main/cpp/` builds the core (the Station
  with it), the picture codecs and `platform/android/` into
  `libragtime_jni.so`, and, beside it, `libsotto.so`
  (`cmake/FetchSotto.cmake`, below).
- **The worker.** In Kotlin one thread owns the seat (`Seat.kt`):
  where the engines are, and how the modem is reached. `LocalSeat` has
  the engines in the app with the three nonblocking TCP streams
  (`HostTransport`), stepped by `RadioModel`; `RemoteSeat` is sitting at
  a desktop Ragtime (above). Partial writes
  stay queued. A failed KISS or command stream reconnects both, after 2,
  4, 8, 15 and then 30 seconds; the session data stream retries by
  itself every 5 seconds.
- **Storage.** Everything is in the app's private files, a folder a
  callsign (`files/stations/<call>/`), with the logs in the desktop's
  formats. A broadcast's number is saved before its bytes are handed to
  a socket.

## Files

A picked document is copied into the station's own folder
(`outgoing/`), at most 300 KB, and only a file under that folder is ever
sent. Received files go to `received/` beside it and broadcast parts to
`broadcast-parts/`. Save a copy writes a finished file wherever
Android's picker says.

A session offer waits for Receive or Decline, and a link that drops
keeps the part that came. A broadcast file waits for Receive, is checked
whole by its digest, and asks for the pieces it missed. A file the
operator broadcast says Sent once all of it has gone, and stays open a
while for stations to ask for pieces. Forget removes a row, not the file.

## Pictures

The phone does with pictures what the desktop does. One from the air is
a JPEG 2000 codestream (kind `0x01`) or a Cool-chic stream (`0x02`), and
nothing else is ever decoded. It shows under its line, softer at first
and sharper as more of it comes. Up to 64 KB it comes without asking;
bigger ones wait for Receive like any file. A tap shows it alone, with
pinch to zoom.

To send one, the + beside the entry line offers Picture and Camera.
Android's photo picker needs no permission, and Android itself reads
whatever it can (JPEG, PNG, WebP, HEIF, GIF, BMP), the right way up.
Camera takes one still with CameraX (`Camera.kt`), turned the right way
up, straight into the sheet; nothing is saved to the phone's gallery,
and the camera permission is asked the first time Camera is picked. A
phone with no camera has no Camera item.

A sheet shows the picture as the far end will see it, decoded from the
very bytes that will go, with its crop, its codec, its longest side
(320, 640 or 1024) and its size on the air (4, 8, 16 or 32 KB) to
choose, and for a broadcast about how long it will take in the gear in
effect. It is shrunk with the desktop's downscaler.

**Crops.** Whole, Square and Subject, one tap each (core's
`picture/Crop`). Neither crop knows what is in the picture; both go by
where it is busy, on a grid of at most 64 cells along the longer side:
the edges' strength and each cell's distance in colour from the
picture's mean, a little weighted to the middle and blurred. Square is
the biggest square, slid along the long side to where what stands out
from the background (the grid over its median) sums most, weighed more
near the square's own middle so the subject lands there. Subject is a
box from the 8th to the 92nd hundredth of that each way, with a margin
of a tenth, at least 40% of the shorter side, between 1:2 and 2:1; a
picture with nothing standing out stays whole.

**Codecs.** JPEG 2000, the default, is coded at once, progressive. Cool-
chic fits a small network to the one picture, sharper for its bytes,
and takes minutes of CPU, so it starts at 320 pixels on the long side.
The fit runs on a native thread of its own (`CoolChicFit` in
`platform/android/AndroidPictures`, the desktop's own encoder) while
`FitService`, a foreground service of its own, keeps the phone awake
and shows its progress in a notification with Stop, so it carries on
with the screen off or Raggety out of sight. The sheet's preview is
the picture as the fit has it, every second or so, as the desktop's
Reception Preview is; settings wait while it fits, Stop keeps the sheet
with Fit again, and a quiet notice says when the picture is ready if
Raggety was out of sight. The file is named `.rcc`, as the desktop
names it; the far end tells the kinds apart by their bytes.

The codecs are the desktop's own (`image/`): OpenJPEG, built into the
app's library (`cmake/FetchOpenJpeg.cmake`), and the Cool-chic port.
`platform/android/AndroidPictures` is the bridge, pixels in and pixels
out. A picture is decoded on a thread of its own, since a Cool-chic one
takes seconds.

**Out loud.** With Read aloud on, a picture arriving is told once, in
the narrator's voice, as it starts to come ("K 7 Q T H sent a picture,
8 kilobytes"): on D2G with Everything, in a ragchew with To me too. A
long press on a picture offers Describe, which reads the sender's
caption: the line the sender wrote nearest to it, before or after,
within two minutes, in the sender's own voice (`Captions` in
`Speech.kt`). Raggety never guesses at what is in a picture; with no
such line the narrator says the sender sent no words with it.

Not there: the stop sign for a picture that is good enough. A picture
that is one flat colour is not sent: it codes to so few bytes that the
shared codec takes it for a picture not yet arrived.

## Gearshift

The desktop's gearshift (`core/src/gearbox/`) picks the mode the phone's
broadcasts go in: lines, check-ins, files and pictures on D2G, and the
gears a seal's repairs may use. It is fed as the desktop feeds it
(`core/src/client/StationGear.cpp`): the modem's `MODES` with their
thresholds, the weakest station heard in 15 minutes, and the 500 Hz
switch. A ragchew's speed is the modem's own affair.

The gears exist only where the modem gives thresholds, Data2G 0.5.1 or
later. With an older modem there are none, the button says so, and
Ragtime sends in the mode the modem is set to. There is no thresholds
file to load on the phone.

Auto is on until the operator taps a gear; the choice, Auto and the path
are kept. Until a station has been heard Auto has nothing to go by, and
the phone sends in the mode the modem is set to and not in the ladder's
lowest gear, which on a real modem can be 29 bit/s: half a minute of
transmitting to say one line.

Field desk shows the gear in effect, its speed and the weakest path. A
tap opens the gearshift: Auto, the path (Calm, Good, Poor, Disturbed)
and the ladder, each gear with its speed, the S/N it needs, its time per
KB and how many dB short the weakest path is for it.

Left out: the width chips (the 500 Hz switch is the only width control),
the noise-floor line (it needs a rig's S-meter), the map of modes, and a
repair gear per file or per station.

## Notifications

While no Ragtime screen is in sight, a notification on the channel
"Calls and messages" tells the operator that a station has called (the
modem answers a ragchew call, so this is the first they hear of it), has
written to them with `@`, has said something in their ragchew, or offers
a file. A tap lands on that ragchew, on Broadcast or on Files, and
coming back to Ragtime takes the notifications down.

`AlertTracker` (`Alerts.kt`) finds them by comparing each snapshot with
what it has already seen. What was there when the connection started,
and what a new ragchew reads back from its log, alerts nobody. There is
one notification a station and kind, its newest line replacing the
last.

Settings has the switch, "Notify me of calls and messages", on by
default. When Android itself is blocking Ragtime's notifications the
switch says so and offers Android's settings.

## Speech

Raggety reads the net aloud with the phone's own text-to-speech engine,
in sight or not. Settings > Read aloud picks how much: Off, To me (the
ragchew, and Broadcast lines addressed to the operator; the default) or
Everything (every Broadcast line too). The operator's own lines are
never read, nor what was on the screen when the connection started, nor
what a new ragchew reads back from its log, and a burst of lines at
once is cut to its last six. Hush, in the top bar while something is
being said, stops it and drops what waits. Other sound ducks while a
line is said.

Each line goes through core's `speech::Lexicon` first
(`core/include/ragtime/speech/Lexicon.h`): a callsign is spelled ("K C
2 G", or "Kilo Charlie Two Golf" with "Spell callsigns phonetically"
on), `@KC2G` is "to K C 2 G", a Q code is spelled, and the common
abbreviations are said in full ("FB" is "fine business", "73" is
"seventy-three"). A station's call is said before its line unless it
said the line before too, in the same place and in the last two
minutes. A line to another station says so ("to W 1 A W").

**Voice actors.** Each station is read by an actor of its own, so
stations can be told apart by ear on a busy net (`Speech.kt`, with
`Speaker.kt` doing the speaking). An actor is one of the engine's
voices on the phone (never one that needs the network) in the phone's
language and any accent of it, at one of six pitches and three paces.
The engine's own voice as it stands is the narrator's, for Raggety's
own words ("K 7 Q T H called you", "K 7 Q T H sent a picture"), and
plays no station. A new station
gets the best actor that no station heard in the last month plays,
else one that no station heard in the last hour plays: every voice at
its own pitch and pace first, then the other pitches and paces. Where
it starts among the voices comes from the callsign (FNV-1a), so a
station tends to sound the same on every phone. A station keeps its
actor from day to day (`cast.json` in the app's files) unless another
station heard in the last hour has it. Settings > Voice actors... lists
the stations with how each sounds; Hear says "This is" and the call in
that voice, Next picks the next actor and keeps it for that station,
and Auto lets Raggety cast it again. An actor the operator picked is
nobody else's.

**Dictation.** The microphone button beside the message line listens
for one utterance with the phone's speech recogniser (`Dictation.kt`),
on the phone where Android can (12 and later), told to expect the
phonetic alphabet, the commands and the calls about (Android 13 and
later). The words so far show under the line. What it heard goes
through `speech::fromDictation` ("kilo charlie two golf" is KC2G, "at"
before a call is `@`, "seventy three" is 73) and is added to the draft;
nothing is sent by dictating. Said on their own, three phrases are
commands: "send it" presses Send (and the narrator says "Sent"),
"scratch that" clears the draft, and "read it back" has the narrator
read the draft. Reading aloud stops while it listens. The microphone
permission is asked for the first time the button is pressed.

## Voice

Voice messages are the desktop's (docs/PROTOCOL.md, "Voice"): a clip
is a `.sot` file of sotto's frames, file kind `0x03`, sent and
repaired as any file. The + beside the entry line has Voice clip, which
opens a sheet: the Rate (2400, 1200, 600 or 400 bit/s, codecs 2 to 5;
the last one picked is kept), Record and Stop, the clip's length and
bytes, Hear it (the clip decoded from the very bytes that will go, as
the far end will hear it), Send and Throw away. On Broadcast the clip
goes to the net; in a ragchew it is offered to the partner. A clip is
at most five minutes. A clip of nothing but silence is not sent.

The microphone is read at the best rate the phone gives (48 kHz where
it can) with Android's noise suppressor on where the phone has one, then
the clip goes through core's `voice::Chain` (the high-pass, the
leveller and the limiter, aimed at sotto's levels; the desktop's
RNNoise is not in the app) and sotto's encoder at 16 kHz. A voice clip
among the messages, or on a Files card, has Play once its file is
whole; it plays at 16 kHz through the speaker, and reading aloud stops
while it does. Clips playing as they arrive, the desktop's
`voice::ArrivalPlayer`, are still to come.

**sotto in the APK.** sotto is MIT, with KISS FFT (BSD-3) built in, and
needs only libm. As on the desktop it is a library of its own, never
linked into Raggety: `cmake/FetchSotto.cmake` fetches sotto with git at
the commit `packaging/sotto.sh` pins and builds `libsotto.so` as sotto's
own Makefile does for `VARIANT=v3.8` (the same sources, defines and
`-ffp-contract=off`, so its frames match every other Ragtime's). `voice::Sotto`
opens `libsotto.so` at run time from the app's own library folder, and
takes it only if it says "sotto v3.8, shape 9-9-8-8". A build without it
says so in the voice sheet.

## Demo mode

Demo mode is for trying Ragtime with no modem, and for a store reviewer
who has none. It runs the real engines against a net inside the app, so
nothing on the screen is faked: `platform/android/DemoAir` puts the
tests' fake data2g-host (`tests/FakeHost.*`) on free loopback ports for
the operator, with four made-up stations beside it, each a real
`HostLink`, `BroadcastChat`, `Seals`, `BroadcastFiles` and `SessionChat`.
The app connects to it exactly as it does to a modem. Nothing of
Data2G's is in it, no audio is made and nothing reaches a modem or a
radio.

- The stations check in one after another within ten seconds, each with
  a line. They never call the roll themselves (a roll call holds the
  channel for a window of Hands), and they do answer the operator's.
- A line to everyone is answered by one station, in turn; a line to
  `@CALL` is acknowledged and answered by that station.
- Three of them take a call, greet, answer what is typed, offer their
  bulletin when a file is mentioned, save a file sent to them and say
  so, and leave after 73. One broadcasts a bulletin file 40 s in and
  every 6 minutes, for Files to take.
- A burst keys the pretend transmitter for 1.5 s, so the TX badge shows,
  and session bytes cross at 400 a second, so a file shows its progress.

The stations are W1QSO, K7QTH, DL3QRM and F5QRN, with made-up operators'
names. Nobody should hold those callsigns: the prefixes are real and the
suffixes are Q signals. The FCC assigns no suffix from QRA to QUZ, so
the two American ones cannot exist. No such rule was found for the
German and the French one; look them up in those countries' registers
before the app is published.

On the screen an amber bar ("DEMO MODE  Simulated stations; nothing is
sent.") lies across the very top and opens Settings. The Demo mode
switch, last in Settings, is the demo: turned on it starts at once,
turned off it ends at once, and Connect and Disconnect, which are for
the operator's own modem, are not shown while it is on. It cannot be
turned on from a ragchew on the air.

A guide's bubble suggests what to try next (`DemoGuide.kt`). It works
out the step from the snapshot alone, so it survives rotation and an
operator who wanders off. A tap on a bubble with a suggested line puts
that line in the right entry field for the operator to send. Hide tips
puts the bubbles away until the next demo, and they step aside while the
keyboard is up.

The demo keeps to itself. It uses the callsign in Settings, or DEMO when
there is none; a demo station with the operator's own callsign is left
out. Its logs and files live in `files/demo/`, wiped at each start,
never in the operator's own folder. The saved address and ports are not
touched, and when it ends the engine is closed and the screen cleared,
so nothing a simulated station said is left to be taken for the air.

## Licences and privacy

About has Privacy and Open source licences, the notices the licences and
Google Play ask to be in the app. Under the callsign, Settings says that
the callsign and locator go out with everything sent. The texts are
[ANDROID_PRIVACY.md](ANDROID_PRIVACY.md) and the repository's `LICENSE`,
copied into the APK when it is built; which notices are owed, and what
Google Play asks for, is in [ANDROID_LICENSES.md](ANDROID_LICENSES.md).

The launcher icon is the desktop's leaf going digital, as an adaptive
icon with a themed layer; `tools/icon/make_android_icon.py` makes its
layers, and the notifications' small leaf, from `app/res/ragtime.svg`.
