# Working on Ragtime

Notes for a fresh Claude (or any newcomer) picking this project up. They
sum up what earlier work learned and what the owner, Jeff (AG7EW,
GitHub `baitisj`), has decided. Where these notes and the code disagree,
the code wins. Fix the note.

## What this is

Ragtime is a plain, friendly desktop chat and file-transfer client for
[Data2G](https://github.com/arodland/Data2G), Andrew Rodland's (KC2G) HF
data modem. It is a sibling of Glissando (`baitisj/glissando`), Jeff's
chirp-mode chat app, and takes its name from the same musical family and
from "ragchew". Three ideas frame everything:

- **Welcome to the D2G net.** D2G is a net that never closes: check in,
  net control asks for traffic, traffic gets passed, and every burst
  teaches the net who hears whom.
- **Sometimes we ragchew.** Operators enter a ragchew (a session) on
  purpose and leave it on purpose, and are off traffic duty meanwhile.
- **Keep in touch.** Every burst heard teaches Ragtime when and on which
  band each friend gets through, so it can say who is likely around now
  and when to check in to find them (Jeff, 2026-10-25: a core value, to
  stress in the docs). Recent work and the path strips are where it
  shows.

Read `README.md` first: it is what Ragtime does, for its users.
`docs/PROTOCOL.md` is what goes on the air (records, frames, sessions,
text coding, seals, roll calls, pictures and voice).
`docs/GEARBOX.md` covers the gearshift. `docs/PLUGINS.md` is the plugin
API (plugins as child processes speaking JSON-RPC on stdio, their App
records `0x50` on the air). `docs/DATA2G.md` is what data2g-host does at the edges Ragtime
touches. `docs/FLIGHT_RECORDER.md` is the host-link recorder, the report
and `--replay`. `docs/HOW_SEALS_WORK.md` is the plain-words primer on seals and
repair (its figures are SVGs in `docs/images/how-seals-work/`); change it
with the code when the seal rules change.
`docs/PICTURE_CODEC.md` is the spec for Cool-chic pictures, the second
picture kind beside JPEG 2000 (its reference code is `tools/codecs/rcc/`,
its test vectors `tests/data/coolchic/`). `docs/MACOS.md` is the Mac
port: building, testing, the release zip and what differs there.
`docs/ANDROID.md` is the Android port: its views, what it does and
does not do yet, how it is built, and demo mode;
`android/README.md` has its build and tests. `docs/ANDROID_LICENSES.md`
is what is in the APK and which notices it owes, with what Google Play
asks for;
`docs/ANDROID_PRIVACY.md` and `docs/ANDROID_RELEASE_NOTES.md` are copied
into the APK, so rebuild it after changing them.

## How it fits together

What the pieces are and the decisions behind them that the code doesn't
say. The specs have the details; the code's comments say who asked for
what and why.

**Core and the link**

- `core/` holds every engine, with no sockets and no wx:
  `link::HostLink` (the opening, the bursts, Hands and calls, over
  `Data2GLink`'s bytes), `broadcast::BroadcastChat`, `Seals` and
  `BroadcastFiles` (D2G), `session::SessionChat` with
  `files::FileTraffic` (ragchews), `broadcast::Stations`, and
  `gearbox::Gearshift`. `MainFrame` wires them; `client::Station` wires
  the same ones for the phone.
- Data2G 1.0 or newer is needed: older ones speak another HF format. An
  older data2g-host gets a note in the Broadcast tab
  (`Event::Type::HostTooOld`).
- **Other modems stay supported,** so what they lack is asked for, never
  assumed: Ion HF (Jesse Forkum's, GitHub `jesseforkum`) takes
  `IONHF ON` as its `DATA2G ON`, and Mercury answers `BCAST OPEN` with
  WRONG and is broadcast to on port 0 (`link/PlainKiss`, "KISS without
  extensions"). Neither does Hands, tells the mode heard or gives
  thresholds. Don't drop a fallback without checking those two.
- A station that isn't running Ragtime gets and shows plain text
  (`text::PlainLines`, PROTOCOL.md "Plain text").
- Gears come only from the thresholds in the host's `MODES`; no Data2G
  figure is ever committed here.

**Broadcast**

- Seals list what we broadcast, listeners ask for what they lack, and
  repairs are Reed-Solomon parity (`files/Parity`). A seal carries its
  round and opens a Hand window; a resend round ends with a Hand call
  (`Seals::callRound`). Rides, waits, backoff and caps are in
  PROTOCOL.md "Seals and repair", the reasons in HOW_SEALS_WORK.md.
- Roll calls go only by Hand call (Jeff, 2026-12-21, for 1.0; the
  RollCall record `0x03` is retired and skipped): `BroadcastChat::callRoll`
  picks the form by the weakest S/N and WIDE in a small net, a host with
  no calls gets a plain check-in with a row saying why (`whyNoRollCall`),
  and a call the host refuses doesn't go (`rollRefused`). Hello bit 2
  ("hears calls") stays, for a seal's second round.
- The station has one Hand window, shared by roll calls, seal rounds and
  plugins (`HostLink::windowBusy`). A window heard holds every burst of
  ours until it ends (`HostLink::holdForHands`), and none opens from a
  ragchew.
- App and file bursts yield the channel and spread out by random slots
  (`HostLink::YIELD_GAP_MS`), so an answer gets through.
- Everything on D2G belongs to a dial frequency: a move of more than
  1 kHz ends a seal's run (PROTOCOL.md "Seals across a QSY").
- The Broadcast log and each station's session log are kept for good,
  rolled into history folders (`history::Pages`), and Search reads them.

**The rig**

- Changing frequency is not "tuning" (Jeff, 2026-12-21): in the window
  and the docs, "tune" means only the antenna tuner (`G TUNE`), and a
  new dial is "change frequency".
- `radio::DialReader` (rigctld) and `rig::HamlibRig` (Hamlib) sit behind
  `app/src/RigControl`. The host's `TXPOWER` is the truth for the TX
  level, never kept in Ragtime's settings; Auto ALC moves it and puts it
  back. The SWR trip sends ABORT and holds sending until cleared.
- While the host transmits, the rig's own PTT is read too (`+t`, or
  `rig_get_ptt` where Hamlib's PTT type is the rig's): a burst the rig
  never keyed for, or keyed for with no ALC and no power, is said in the
  status bar and the flight recorder, and Auto ALC takes no step from it
  (Jeff, 2026-12-21, after a data2g-gui that lost its rigctld;
  `TxMeters::Burst::notKeyed` and `silent`).
- Outside the US data segments Ragtime only receives (`radio::Bands`;
  60 m by channel).
- The Ear (`core/src/ear/`, `app/src/EarFrame`) puts the filter back as
  it found it on quitting. Hamlib 4.7 can't read an FT-891's shift once
  it is on, so `HamlibRig` takes it as written then.

**Pictures and voice**

- Pictures are files of kind `0x01` (JPEG 2000) and `0x02` (Cool-chic,
  ported from Orange's code in `image/src/coolchic/`, BSD-3 notice
  kept). From the air only those two are ever decoded.
- Sends (`picture::SendStore`, `app/src/SendMaker`) are pictures coded
  ahead of time; a slower gear gets one cut short (`image::cutToFit`),
  with no change to the protocol.
- Voice is sotto, Jeff's vocoder, loaded at run time and never linked
  (`voice::Sotto`), pinned in `packaging/sotto.sh`: codecs 2 to 5 are
  2400, 1200, 600 and 400 bit/s with a 4-8 kHz hiss band. The microphone
  goes through `voice::Chain`; the noise reducer is RNNoise 0.1.1 (0.2
  would download its model at build time).
- `voice::devices` leaves out every sound card a data2g program uses.

**Plugins** (docs/PLUGINS.md) are child processes speaking JSON-RPC on
stdio. `plugin::Link` is one plugin's end of the wire,
`plugin::Switchboard` stands between them and the air, and
`app/src/PluginHost` runs them. They show themselves only in tabs, in
cards and on Globus, drawn by Ragtime from their paint ops (no tkinter,
no windows of their own). What a plugin may do beyond chat (send on the
air, seal, raise Hands, read the station with `state.get`, set the
reporting locator, unrestricted airtime) needs its manifest to ask and
the operator's tick, all in one Permissions window per plugin
(`app/src/PluginPermissionsDialog`, Jeff 2026-12-22). Reading the
station is off by default and only reads (`client::deskState`); plugins
never operate the desk. Telautograph is the API's
testbed, Snow Globus the painted layers'; tic-tac-toe is only the
bench's.

**Ways in besides the window**

- `client::View` is the snapshot and the actions, shared by a phone at a
  desktop (`app/src/SeatServer`, `client::Wire`) and by ragtimectl
  (`app/src/ControlSocket`, KJ4PRT's idea, GitHub `positivecontrols`),
  so they never disagree. Both are off by default. The socket speaks
  JSON-RPC 2.0 as plugins do (`client::control`, Jeff 2026-12-22), with
  dotted snake_case method names; ragtimectl keeps its short words and
  builds the requests.
- Raggety is the Android app (`android/`, docs/ANDROID.md), begun by Tim
  Vetter (GitHub `finitor`), as the Mac port was. It has its own version
  (`android/app/build.gradle.kts`), is debug-signed and is not on Google
  Play. It never bundles or starts Data2G.

**Spotting** (docs/PSKREPORTER.md): reports to PSKReporter and reads its
feed, both off by default. The mode is `DATA2G`. A host that says
`BENCH` is never reported.

**The flight recorder** (docs/FLIGHT_RECORDER.md) keeps the host link's
lines and bytes. A report leaves out settings named like a secret
(`link::reportableSetting`): keep any future private key out of names
that rule misses, and out of the flight folder.

**Translations.** French, Spanish, German and Russian, gettext's in
`po/`. In the app `_()` (ASCII), `wtr()` (UTF-8 literals) and `wxPLURAL`;
in core `tr`, `trn` and `subst` with `{0}` places (French moves them),
`RT_N_` for tables translated where shown, `colon()` for a joined ": "
(French spaces it), `shortMonth`, and `dateText` for `%b`. The C locale
stays, so numbers parse and print the same in every language. Never
translated: what goes on the air (Q-codes, "Please send ... again",
roll-call and seal records), the flight recorder's notes and burst
labels as recorded, config keys, plugin logs and reports. After changing
strings, `cmake --build build --target ragtime_po_update` regenerates the
template and merges it into each `.po`; translate the new and fuzzy
entries and keep `msgfmt --check` clean. Every dialog fits 1366x768 in
each language; Settings, the PTT note on its Rig tab and the gear words
on the microphone deck are where long translations show first. The terms:

- French: Diffusion (Broadcast), rapport (gear), boîte de vitesses,
  appel (roll call), annonce, Main (Hand), sceau, réparation, salve
  (burst), morceau (piece), radio (rig), cadran (dial), Oreille (Ear),
  Trafic récent, extensions (plugins), S/B; ragchew, Globus,
  Telautograph, D2G, locator and Q-codes stay as they are.
- Spanish: Difusión, marcha, caja de cambios, pase de lista,
  presentación (check-in), Mano, sello, reparación, ráfaga, fragmento,
  equipo (rig), dial, Oído, Tráfico reciente, complementos, Escuchas
  (spotting), S/R.
- German: Rundspruch, Gang, Gangschaltung, Namensaufruf, Anmeldung,
  Hand, Siegel, Reparatur, Burst, Stück, Funkgerät, Skala (dial), Ohr,
  Letzte QSOs, Plugins, Sprachnachrichten (the voice tab, Sprache being
  Language), S/N.
- Russian: Вещание (Broadcast), скорость (gear: передача would read as
  transmitting), коробка скоростей, перекличка, отметка, Рука, печать,
  восстановление, пакет (burst), фрагмент, трансивер, шкала, Ухо,
  Недавние связи, плагины, С/Ш; it has three plural forms.

**Spelling** (`text::SpellCheck`, `app/src/SpellBackend`) uses the
system's own checker, found at run time and never linked.

## Rules Jeff has set

**The repository** (2026-11-20)

- No localisms: no hostnames, absolute paths of anyone's machine, private
  links (Claude Docs, artifacts) or notes about one build sandbox. Write
  for someone who has only this repository. Paths in examples are
  relative to the checkout, or plainly made up (`/home/op/...`).
- No development-only documents: no handoffs, roadmaps, work logs or
  dated test reports. Docs describe what Ragtime is and does, how to
  build, test and release it, and what goes on the air.
- No one-off test setups: tests and benches are ones anyone can run from
  the checkout (ctest, `ragtime_fake_air`, the pretend radio). Setups tied
  to particular hardware or machines stay out.
- Every platform with a build has a release recipe in `packaging/` and a
  job in the full CI run that builds, tests and keeps its files.

**Data2G**

- Never pull Data2G code in: no vendoring, submodule, linking or copied
  snippets. Ragtime talks to a separately running `data2g-host` over TCP:
  KISS on 8100, commands on 8300, and the session byte stream on the
  command port + 1 (8301). `docs/DATA2G.md` sums up the host as Ragtime
  meets it, read from Data2G's source at a pinned commit.
- Don't guess how Data2G behaves: read it (Andrew's advice, 2026-10-25).
  Clone https://github.com/arodland/Data2G and start with its `docs/broadcast.md`, `docs/arq.md`,
  `data2g/host.py`'s docstring and `data2g/kisslink.py`. Reading is fine,
  copying code is not. When something you need isn't in
  `docs/DATA2G.md`, or Data2G has moved past its commit, read the source
  and update that page in the same PR.
- Never start `data2g-host`; the operator runs it. Ragtime never plays
  to the radio's sound card or opens its ALSA devices. Voice records
  and plays only on the operator's own microphone and speaker, never a
  card a data2g program uses (`voice::devices`). The Ear only records,
  through PipeWire (WASAPI's shared mode on Windows), alongside
  data2g-host, passive on the host's card and with a long latency so
  the host never notices. It keys the rig only with "Key the rig when
  data2g-host keys" ticked (Settings > Rig, Hamlib only, off by
  default), following the host's PTT ON/OFF and unkeying by itself on
  a dropped link, a rig failure, quitting and after 180 s (Andrew's
  suggestion, 2026-10-26, for rigs whose drivers can't be opened twice).
  With the SWR trip ticked, on two readings over 3:1 it sends the host
  ABORT, and with Hamlib also unkeys the rig, whoever keyed it.
- Glissando dropped its own Data2G mode on 2026-10-22 (glissando PR
  #113), so Ragtime is the only Data2G client. Never change Glissando's
  chirp modem behaviour from this project.

**Protocol**

- A new protocol from scratch, with no Glissando compatibility or
  interop. Broadcast group `D2G`, never `GLISS`.
- Every record carries the sender's callsign, a sequence number and the
  time, so a listener who fades in mid-stream knows who it is. No session
  tags in place of callsigns.
- Text is coded with Glissando's ham-table Huffman code (`HamText`), but
  signatures and seals cover the exact UTF-8 bytes typed, with no
  normalisation.
- Signed, never encrypted (Part 97, 97.113(a)(4)). No TLS on mesh links.
- Plain chat must work on a poor link with no seal or signature holding
  it up. Never call seals cheap: at Data2G's lowest working rungs, 350
  bytes take 30 to 60 s to send reliably (Andrew, 2026-10-22).
- No chain of custody or relay stamps: the originator's signature is
  enough.
- Never send an all-zero frame: it passes the CRC.
- 300 KB hard cap on any item over HF. Nodes relay up to 32 KB unattended
  by default.
- Sensitivity and timing windows are defined in Data2G modes and their
  airtimes (from the host's `MODES`), never in Glissando tempos.

**Sessions and the screen**

- A session (ragchew) starts only when the operator presses **Call**
  (or double-clicks a callsign, Jeff 2026-11-13) or accepts one, and
  ends only on **Leave**. Selecting things never opens or
  closes one, and a quiet link shows as quiet, not closed.
- The tabs start in this order: Broadcast, Session (pops open when a
  session starts, greyed when none), Files. More may follow Files
  (Jeff, 2026-11-25: add-ons are coming): Search, while it is open.
- The window works at 1280×720, and every dialog fits a 1366×768 screen.
- Plain but fun: system theme and standard widgets, no Chaotica art. The
  globe ("Globus"), the gearshift and the 1950s radio vocabulary are
  welcome. "Curmudgeons" and "lids" are flavour words for the docs and UI
  copy, never defined terms in the spec.
- The radio is the source of truth for frequency: change it only when the
  operator asks, by picking a frequency on the dial (the hot frequencies,
  Custom..., or Ctrl or Shift with the wheel), through rigctld (`F`) or
  Hamlib, never while transmitting. Ragtime reads the dial and the
  transmit meters from
  rigctld (`\chk_vfo`, `f`, `G ?`, `+t`, `+m`, `+l` levels, `+u MN` and
  `+p DSP_IF_NOTCH_W` only: the operator's
  rigctld is shared), or from the rig it
  opens with Hamlib, where PTT is the only thing it sets unasked, the SWR
  trip (off by default) the only thing that sets the power, to 0. The
  Ear, with its own box ticked (off by default), is the only thing that
  sets the receive filter's width, PBT and manual notch, never while
  data2g-host transmits,
  through Hamlib or rigctld (`M`, `L PBT_IN`, `L PBT_OUT`,
  `L NOTCHF_RAW` and `U MN`, Jeff's OK 2026-10-26; for a Yaesu or a
  Kenwood, `L NOTCHF`, the notch in Hz, where there is no NOTCHF_RAW, and
  `L IF`, IF SHIFT, where there is no PBT, Jeff 2026-11-26; the notch's
  width, `P DSP_IF_NOTCH_W`, where the rig has that control, Jeff
  2026-11-28). The tune button between the dial and the ear (Jeff,
  2026-12-05) starts
  the rig's antenna tuner when pressed, never while transmitting or with
  the SWR trip tripped: Hamlib's `RIG_OP_TUNE`, `G TUNE` through
  rigctld, shown only for a rig whose backend lists TUNE, and our bursts
  wait 10 s while it matches (`HostLink::holdForTuner`). The Ear's
  filter, a picked frequency and the tune button are the only set
  commands Ragtime ever sends rigctld. It
  never keys through rigctld (NET rigctl is left out of the Hamlib
  list).

## Layout

| Path | What |
| --- | --- |
| `core/` | `ragtime_core`, the socket-free library: no wx, no sockets in the engines, all unit-tested. Headers in `core/include/ragtime/`, sources in `core/src/`, one subfolder per area: `protocol/`, `link/`, `text/`, `files/`, `globus/`, `gearbox/`, `broadcast/`, `session/` (`StreamLog` for cuts), `history/` (the chat logs' rolled files, read back a page at a time), `search/` (the Search tab's search over the logs), `client/` (`Station`: one station's engines behind a JSON snapshot and string actions, for Raggety and, later, a phone seated on a desktop), `speech/` (`Lexicon`: ham chat as words a voice says well, and dictation back into ham text, for Raggety's speech), `radio/` (the dial from rigctld, the position from gpsd, the US data segments, the path log, Recent work, the rig settings, the PTT follower and the hot frequencies), `picture/` (inline pictures with no codec: the image, DPID downscaling, EXIF orientation, what fits a number of seconds, and the square and subject crops), `ear/` (the Ear's spectrum, finding data2g-host's sound card in PipeWire's graph, the host's process by its port, Data2G's passbands, the filter's edges from the noise, the filter model, its trials and Calibrate), `voice/` (the `.sot` voice file, the pitch strip, voice airtime; and the voice chain from the microphone to sotto: high-pass, leveller, limiter, resampler, P.56 and the Level check, with the noise reducer handed in; the microphones and speakers with the radio's card left out, and the microphone Test's verdict; no codec), `spot/` (PSKReporter: the IPFIX datagrams, the spotting rules, an MQTT client with no sockets and the feed's spots). Add sources to `core/CMakeLists.txt` |
| `denoise/` | `ragtime_denoise`: RNNoise as the voice chain's `voice::Denoiser` (`denoise::makeRnNoise`). RNNoise 0.1.1 (BSD-3) is fetched with git at configure time and its C built here without our warning flags; `-DFETCHCONTENT_SOURCE_DIR_RNNOISE=<checkout>` builds offline, and `-DRAGTIME_RNNOISE=OFF` gives a stand-in that makes none |
| `audio/` | `ragtime_audio`: `audio::VoiceAudio`, voice's microphone and speaker (PipeWire or WASAPI, never the radio's card); `audio::EarAudio`, the Ear's listener, PipeWire loaded with `dlopen` (never linked) on its own thread, or on Windows WASAPI in shared mode (`WasapiEar.cpp`) on a thread of its own; `processListeningOn` (the host's process by its port: /proc, or Windows' TCP table); on macOS Core Audio, from `platform/macos/`; with `-DRAGTIME_PIPEWIRE=OFF` stand-ins that say the Ear can't listen and voice can't record |
| `platform/macos/` | The Mac's own code (Tim Vetter's port): Core Audio voice and Ear (`CoreAudioVoice.mm`, `CoreAudioEar.mm`, devices, the radio's devices left out by the modem processes using them), the microphone permission, `/dev/cu.*` serial ports and where sotto's dylib is looked for. The audio and rig libraries pick these sources only on Apple (`docs/MACOS.md`) |
| `platform/android/` | The Android app's own native code (Tim Vetter's port): `AndroidPictures` (picture coding, pixels in and out) and `DemoAir` (demo mode's net: `tests/FakeHost.*` and made-up stations, stepped on a thread of its own). Built with core's `client::Station` (the engines behind one snapshot and string actions, `core/src/client/`) into `libragtime_jni.so` by `android/app/src/main/cpp/`, and into the `tests/android/` tests on the desktop; `tests/client/` tests the Station |
| `image/` | `ragtime_image`: the picture codecs, `image::load` (JPEG 2000, WebP, HEIF from disk), `image::encode` and `image::decode` (JPEG 2000 only, from the air). Kept out of core (no codecs there); with `-DRAGTIME_PICTURES=OFF` a stand-in that says pictures can't be made or shown. `cmake/BuildImageLibs.cmake` builds the four libraries statically for Windows (`-DRAGTIME_BUILD_IMAGE_LIBS=ON`) |
| `rig/` | `ragtime_rig`: `rig::HamlibRig`, the rig opened with Hamlib on a thread of its own, Hamlib's rig list and the serial ports. Kept out of core (no ports there); with `-DRAGTIME_HAMLIB=OFF` a stand-in that says Hamlib is missing |
| `app/` | The wxWidgets app (`app/src/`). It draws and wires; logic goes in core. `MainFrame` is the one main window and owns the engines; `HostConnection` (data2g-host), `RigConnection` (rigctld: questions, and the Ear's filter settings), `SpotConnection` (PSKReporter's UDP and its MQTT feed) and `GpsdClient` (the position from gpsd, asked for now and then) are the only code with sockets, and `RigControl` holds the rig as Settings > Rig has it; `Prefs` holds every wxConfig key, and `appDataDir()` is where Ragtime keeps its own files (never wx's `GetUserDataDir()`: on Linux that is `~/.Ragtime`, the settings file); `app/src/globus/` is the Globus pane (`GlobusPanel`, `GlobusView`, `GlobusToggle`) |
| `android/` | The Android app, a Gradle project of its own (`android/README.md`): Kotlin and Compose in `app/src/main/java/org/ragtime/radio/` (`MainActivity` draws the four views, `RadioModel` owns the worker and the state, `Seat` is where the engines are (`LocalSeat`: in the app, over `HostTransport`'s sockets), `RadioService` the foreground service, `NativeCore` the JNI calls), the JNI library in `app/src/main/cpp/` (`Jni.cpp`, with a CMake of its own over core, `ragtime_image` and `platform/android/`), device tests in `app/src/androidTest/` and JVM tests in `app/src/test/`. The top-level CMake build never enters it |
| `plugins/` | Code for plugins, which run outside Ragtime: `python/ragtime_plugin/` (the Python package, `Plugin` and `FakeRagtime`; standard library only, Python 3.8 or later), its tests in `python/tests/` (ctest `ragtime_python_plugin_sdk_test`) `python/examples/hello/` (the Hello template plugin, with its `plugin.json`), `python/telautograph/` (Telautograph, the whiteboard: `telautograph/` its code, `tests/` ctest's `ragtime_telautograph_test`, README.md its bytes), and `python/snow_globus/` (Snow Globus, Christmas lights and snow on Globus in painted layers: ctest's `ragtime_snow_globus_test`, README.md its physics) |
| `tests/` | ctest unit tests for core, plain executables on `tests/Check.h` (`CHECK`, `CHECK_EQ`). Add one with `ragtime_test(<name> <source>)` in `tests/CMakeLists.txt`. `FakeHost.*` is a fake data2g-host on loopback sockets (POSIX, so its test and the bench build only `if(UNIX)`); `FakeAirMain.cpp` is the bench `ragtime_fake_air`, and `ReplayHost.*` its `--replay`; `VoiceSynth.h` makes synthetic voices for the voice tests, and `VoiceChainMain.cpp` is `ragtime_voice_chain` (a WAV through the voice chain); `ChatListTest.cpp`, `KeptRowsListTest.cpp`, `RecentWorkPaneTest.cpp`, `PictureReaderTest.cpp` and `PicturePreviewTest.cpp` (GTK only) are the wx tests, on real windows (`ragtime_widget_test` in `app/CMakeLists.txt`); `macos/` has the Mac's own tests (Core Audio, sotto in a bundle, the app quitting cleanly); `android/` has the Android adapter's tests (`ragtime_android_*_test`: the client, files, the gearshift, pictures and demo mode on fake hosts, with no phone; `Phone.h` is their pretend phone), built `if(UNIX)` |
| `tools/` | Reference scripts: `icon/` (`make_leaf_svg.py` draws the icon, the Maple Leaf Rag's leaf going digital, as `app/res/ragtime.svg`; `make_icons.sh` renders its PNG and ICO; `make_android_icon.py` makes the Android app's vector icons from the same SVG), `globe/` (sunlit globe renderer, and the generators of the map tables in `core/src/globus/`: coasts and borders from Natural Earth, the big lakes from `ne_110m_lakes.geojson`, state and province lines from Natural Earth's 1:10m admin-1 lines, fetched for the run, for the countries in `gen_admin1_lines.py`), `gearbox/` (ladders), `ear/` (`pretend_radio.sh`, a pretend radio and data2g-host recorder in PipeWire for the Ear, and `make_radio_noise.py`, its audio), `ham_table/` (text table 0 generator and corpus: `gen_table.py --check`), `gcc16/check.py` (GCC 16 check), `android-smoke.sh` (builds the Android app and runs its device tests against a `ragtime_fake_air` you started), `codecs/` (`rcc/`, the reference code for Cool-chic pictures, and the scripts that check the C++ port against Cool-chic's own code: docs/PICTURE_CODEC.md, "Reference code and test vectors"), `ragtimectl/` (the control socket's command line) |
| `cmake/` | CMake helpers. `ragtime_warnings(<target>)` gives every target `-Wall -Wextra` and, with `RAGTIME_WERROR` (on by default), `-Werror`; `Toolchain-mingw64.cmake` (the Windows cross build), `BuildWxWidgets.cmake` (wxWidgets 3.2.9, 3.2.11 on the Mac, cloned and built statically with `-DRAGTIME_BUILD_WX=ON`), `BuildHamlib.cmake` (Hamlib 4.7.2, as Data2G's packages carry, cloned and built statically with autotools, `-DRAGTIME_BUILD_HAMLIB=ON`, for the AppImage, Windows and the Mac; its poll thread, on by default since 4.6, is turned off when the rig opens), `BuildImageLibs.cmake` (OpenJPEG 2.5.3, libwebp 1.4.0, libde265 1.0.15 and libheif 1.18.2 cloned and built statically, `-DRAGTIME_BUILD_IMAGE_LIBS=ON`), `EmbedFile.cmake` (the window icon built in), `BuildSotto.cmake` (libsotto built when configuring, if missing), `FetchOpenJpeg.cmake` (OpenJPEG 2.5.3 alone, cloned and built in, `-DRAGTIME_FETCH_OPENJPEG=ON`: JPEG 2000 with no WebP or HEIF, as the Android app builds its pictures), `FetchSotto.cmake` (libsotto fetched at the pin and built as a library of its own, for the Android app) |
| `packaging/` | Release recipes: `linux/make-appimage.sh` (with `ragtime.desktop`), `windows/make-zip.sh` (with the zip's `README.txt`), `macos/make-zip.sh` (on a Mac; the bundle's CMake, `Info.plist.in`, the icon, `check-bundle.py`, `entitlements.plist` and `build-sotto.sh` for the dylibs are beside it; Developer ID signing and notarization with `MACOS_SIGN_IDENTITY` and `MACOS_NOTARY_PROFILE`). All write to `dist/`, named by `release-name.sh`. `sotto.sh` pins sotto's commit and `build-sotto.sh` builds libsotto (needing only libm; its licences, sotto's and KISS FFT's, go beside it) |
| `docs/` | The specs and how-tos: the protocol, Data2G, the gearshift, seals, Cool-chic, the flight recorder, the Mac and Android. Change them in the same PR as the code they describe. `docs/images/readme/` holds the README's screenshots, taken on the bench (`ragtime_fake_air`) at 1366×768 and squeezed with `pngquant`; retake one when its screen changes much |
| `po/` | The translations: `LINGUAS` (the languages), `de.po`, `es.po`, `fr.po` and `ru.po` (German, Spanish, French, Russian), `ragtime.pot` (the template, from `ragtime_pot`) and `Translations.cmake` (compiling them, and the `ragtime_pot` and `ragtime_po_update` targets) |

The version is `project(ragtime VERSION ...)` in the top-level
`CMakeLists.txt`, with `RAGTIME_PRERELEASE` under it for what a
pre-release says after it (`pre` for 1.0.0-pre, empty for a release); core
gets both from the generated `ragtime/Version.h`.

## Build and test

Ubuntu 24.04 needs `build-essential cmake pkg-config libwxgtk3.2-dev
libgtk-3-dev libhamlib-dev libpipewire-0.3-dev libopenjp2-7-dev
libwebp-dev libheif-dev libheif-plugin-libde265 gettext git` (gettext's
msgfmt for the translations, or English only; GTK for the ham phrase
highlight in the entry lines, `PhraseHighlight`; Hamlib for Settings >
Rig, or `-DRAGTIME_HAMLIB=OFF` to build without it; PipeWire's headers
for the Ear, or `-DRAGTIME_PIPEWIRE=OFF`. The Ear loads libpipewire when
it opens, so the build doesn't link it. OpenJPEG, libwebp and libheif
for inline pictures, or `-DRAGTIME_PICTURES=OFF`; `-DRAGTIME_HEIF=OFF`
leaves out only HEIF. RNNoise, for the voice chain, needs nothing
installed: configuring clones it from GitHub, or `-DRAGTIME_RNNOISE=OFF`.
libsotto, for voice, is built when configuring if none is found
(`cmake/BuildSotto.cmake` runs `packaging/build-sotto.sh` into
`build/build-sotto/out`, once per pinned commit; git, a warning
if it can't, `-DRAGTIME_BUILD_SOTTO=OFF` to skip; Linux only).

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j$(nproc)
    ctest --test-dir build --output-on-failure

Tests are on by default (`-DRAGTIME_TESTS=OFF` turns them off), and
every test runs headless, the app included (`ragtime --version`), but
the wx tests: `ragtime_chat_list_test`, `ragtime_kept_rows_list_test`,
`ragtime_recent_work_pane_test`, `ragtime_picture_reader_test` and
`ragtime_picture_preview_test` (GTK only)
(`ragtime_widget_test` in `app/CMakeLists.txt`) use real windows, so
they need a display (`DISPLAY=:91` with Xvfb) and are skipped without
one.
`-DRAGTIME_APP=OFF` builds only core, the rig library and their tests,
with no wx needed. Rig tests use Hamlib's dummy rig (model 1), never a
real radio.

CI (`.github/workflows/build.yml`) runs only the Ubuntu 24.04 build with
tests on each PR (Jeff's choice, 2026-10-22: threads already build and
test before pushing). Nothing runs on a push to `main`. The full set runs
only when started by hand (Actions > Build and test > Run workflow, or
the GitHub `actions_run_trigger` tool on the branch): Ubuntu, the same
build and tests in the `gcc:16` image with `-Werror` at `-O2`
(RelWithDebInfo) and `-O3` (Release), the Windows cross build with the
unit tests run under Wine, the AppImage, the macOS app on GitHub's
Apple Silicon and Intel runners, and the Android app (Raggety:
`packaging/android/make-apk.sh`, with lint and the JVM's tests). The
last four keep the zips, the AppImage and the APK as the run's
artifacts, each under its release name and not wrapped in another zip, and a last job writes
`SHA256SUMS-<version>` over them as one more. Start a full run on a PR that
changes CMake, packaging or platform code, and always on a release PR.
Before pushing C++, run `tools/gcc16/check.py` (needs Docker): it
compiles every source in `gcc:16` at both levels without apt. The
Ubuntu jobs also build and run the native tests of the Android app
(`tests/client/`, `tests/android/`); only the full run builds the APK.

**The bench.** `build/tests/ragtime_fake_air` runs two fake data2g-hosts
on one shared air (A: KISS 8100, commands 8300; B: 8110 and 8310) and a
few bot stations that check in, chat and answer `@` messages. Point a
Ragtime at each host with its own settings file, `ragtime --config
a.conf`, to try the window with no Data2G and no radio. The bots that
take sessions answer a Call and ragchew (send them 73 and they leave);
`--call AG7EW` has one call you half a minute in and offer you its
bulletin 20 s later, and `--fade` gives their sessions a 45 s fade every
two minutes, for Link quiet. Bots save the files you send them (in the
temp folder) and offer their bulletin again when you mention a file;
`--rate BPS` caps session bytes (400 a second by default) so transfers
take a while. The bots react to about one line in two. `--replay FOLDER` plays a flight recording (a report's
`flight/`) on host A's ports instead of the air, with `--from TIME` and
`--speed X` (docs/FLIGHT_RECORDER.md). The bots seal what they broadcast, answer repair requests
and take broadcast files without asking; `--loss PCT` has hosts A and B
lose that share of the group frames they hear, so repairs happen, and
`--files` has the first bot broadcast a bulletin file a minute in and
every 6 minutes. `--voice` has the last bot broadcast a made-up voice
clip 40 s in and every 4 minutes, and bots answer a session voice
message with one (`RAGTIME_SOTTO` names the `libsotto.so` to play them);
`--voice-file FILE.sot` has them offer that clip in a ragchew instead
of their bulletin, so it plays while it arrives (slowly with `--rate
150`). `--app-bot tictactoe` has the first bot that takes sessions play the
bench's tic-tac-toe (app 4, `tests/TicTacToe.h`) with anyone
who invites it, on D2G or in a ragchew; `--app-bot telautograph` has
it draw a little on Telautograph boards shown to it (sealed on a sealed
board, so `--loss` brings repairs), and open one of
its own on D2G, sending what a station that asks for it lacks, tallying
an unsealed board a minute after its last batch and asking the owner
when a tally shows it lacking (`tests/TelautographBot.h`, its bytes checked against
the plugin's in `ragtime_telautograph_bot_test`). A call
from host A or B is answered on its second try, and each host says
`BUSY ON` and `BUSY OFF` around the others' group bursts. The hosts report SNRs,
each bot at its own strength; `--no-snr` plays a host from before Data2G
PR #98; `--lose-headers PCT` loses that share of the burst headers
hosts A and B hear, so the HEARD line names no call and the SNR comes
on the frames' Hand reference. `--newer PCT` reports that share as
`BCAST n NEWER` (a later Data2G format the host can't read, Data2G
PR #469), and `--status-keys` ends HEARD, LOST and DROPPED with
key=value words as that issue allows. `--pskr PORT` plays PSKReporter on
loopback, its UDP reports printed decoded and its MQTT feed on the same
TCP port, a bot hearing each subscriber now and then
(docs/PSKREPORTER.md, "On the bench"). `--rig PORT` plays a rigctld for the dial (14.105 MHz, or
`--dial HZ`; `--dial-hop` moves it outside the data segments one minute
in three; `--rig-vfo` plays a rigctld started with `--vfo`;
`--rig-unkeyed` plays a rig that never keys when host A says it does,
its `+t` 0 and its ALC and watts 0;
`--rig-yaesu` plays a Yaesu, with no PBT and the notch in Hz (`+l
NOTCHF`, `L NOTCHF`) instead of NOTCHF_RAW, IF SHIFT (`+l IF`, `L IF`)
and an FT-891's widths, and an FTX-1's notch width (`+p DSP_IF_NOTCH_W`,
`P DSP_IF_NOTCH_W 0` or `1`, 1 at first); it lists TUNE for `G ?` and
takes the tune button's `G TUNE` (`--rig-no-tuner`: a rig without a
tuner, so no button); it answers
the meters too, its SWR 1.3 or `--rig-swr X`, an ALC that follows host
A's `TXPOWER` for Auto ALC, and the S-meter, -40 dB over S9 or
`--rig-noise DB`) and prints anything it is
sent but `\chk_vfo`, `f`, the levels, `+m`, `+u MN` and the Ear's
settings (it starts at USB, a 2400 Hz filter, PBT centred and the notch
off at 0.5, whatever the pretend radio's filter is, takes `M`,
`L PBT_IN`, `L PBT_OUT`, `L NOTCHF_RAW` and `U MN`, prints each
as `fake rigctld set: ...`, and answers with them after; a frequency, `F`,
the same, and the dial reads it after). For Hamlib with no
radio, pick maker Hamlib, model Dummy in Settings > Rig: a pretend rig
at 145 MHz, which "Key the rig" keys at the fake hosts' PTT. Headless:
`Xvfb :91 &`, `DISPLAY=:91 ragtime ...`, `xdotool` to click and type,
`import -window root` for a screenshot. Never point the bench at the
ports of a real data2g-host that is running.

For the Ear, `tools/ear/pretend_radio.sh up` (needs PipeWire with
`pipewire-pulse`, `pactl`, `pw-play`, `pw-cat` and python3-numpy) makes
a pretend radio source with Data2G-like bursts and a stand-in
`data2g-host` recording from it; `... down` removes them.
`build/tests/ragtime_ear_probe --seconds N` prints what the Ear finds
and hears, with no window (`--span HZ` up to 12000). Headless, PipeWire needs
an `XDG_RUNTIME_DIR` of its own, a session D-Bus there, then `pipewire`,
`wireplumber` and `pipewire-pulse` started in the background; and
`openbox` on the Xvfb display, or floating windows stack wrong. Never
point either at the radio's USB codec.

**Windows.** `packaging/windows/make-zip.sh` cross-compiles with Ubuntu's
`g++-mingw-w64-x86-64-posix`, cloning wxWidgets and Hamlib into
`build-win` the first time (or set `RAGTIME_WX_SOURCE` and
`RAGTIME_HAMLIB_SOURCE` to checkouts; Hamlib needs `autoconf automake
libtool`), and
`ctest --test-dir build-win` runs the tests under Wine (`wine64`). The exe
links everything in, so it needs no DLLs beside it. Windows file names
ignore case: a test that saves `two.bin` beside `TWO.BIN` overwrites it.
The bench's fake hosts are POSIX, but `wine ragtime.exe` talks to a Linux
`ragtime_fake_air` on loopback.

**Android.** The app builds with Gradle, apart from the CMake build
above: JDK 17, Android SDK 36 and NDK 28.2 (`JAVA_HOME`, `ANDROID_HOME`;
the pins are in `android/README.md`), then `cd android && ./gradlew
:app:assembleDebug :app:lintDebug`. The first configure clones OpenJPEG
from GitHub. Three kinds of test: the adapter's, under ctest with the
rest (`ctest -R android`, no phone needed); the JVM's,
`./gradlew :app:testDebugUnitTest`; and the device's, which need a phone
or emulator on adb and a `ragtime_fake_air` running:
`tools/android-smoke.sh SERIAL [PORT_OFFSET]` builds, installs, forwards
the bench's ports and runs them (an offset of 10000 for a phone whose
own Data2G TNC holds 8100 and 8300), then puts the app's saved settings
back. Never point them at a modem that is on a radio.

## Releases

1. A PR sets the version, `project(ragtime VERSION ...)` and
   `RAGTIME_PRERELEASE`, and gets a full CI run, started by hand on its
   branch (no `[skip ci]`).
2. After Jeff merges it, build from the merge commit:
   `packaging/linux/make-appimage.sh` and `packaging/windows/make-zip.sh`
   (and `packaging/macos/make-zip.sh`, which needs a Mac).
   Or take the AppImage, the zips, the APK and `SHA256SUMS-<version>`
   from a full CI run on that commit: each artifact is the file itself
   under its release name, not wrapped in another zip, and the run summary prints every
   sha256sum, so check the downloads against it (`sha256sum -c`). Files
   are named `Ragtime-<version>-<hash>-...` (`release-name.sh`), and
   the release carries them under those names (Danny K5CG's ask).
3. Building by hand, write `SHA256SUMS-<version>` beside the files
   (`sha256sum`). Either way, smoke-test headless: the AppImage under
   Xvfb and `ragtime.exe` under Wine, each against `ragtime_fake_air` (the Mac zips are tested by
   their CI jobs' ctest).
4. Draft release notes: say whether it talks to the last release (a
   protocol change breaks that), that data2g-host is the operator's to run
   (never bundled or started), and which Data2G it needs. Credit sotto
   (MIT, with KISS FFT, BSD-3) and the CC BY 4.0
   datasets its codebook was trained on, as the README's "Credits" does.
5. Jeff tags `v<version>` on the merge commit and publishes. From 1.0.0 on
   versions have no "beta", and only a version with a `RAGTIME_PRERELEASE`
   (`v1.0.0-pre`) is marked pre-release.

## Code

- C++17, wxWidgets, CMake, the same toolchain as Glissando. The AppImage
  and the Windows zip follow Glissando's recipes (its `docs/APP.md`),
  simpler for having no audio or codec2. The Mac build (Apple Silicon
  and Intel, a zip each) is in `docs/MACOS.md`; there is no Linux ARM
  build yet. The Android app is Kotlin and Compose over the same core
  (`docs/ANDROID.md`).
- Engines worth porting from Glissando (logic and tests, adapted to the
  new records): `Data2GLink` (KISS, command lines, `MODES`, session
  stream), `Data2GFileTransfer`, `Data2GBroadcast`, `Sha256`, `HamText`
  with `prototype/ham_table/` (table generator, phrases), and `Globe`
  (`app/src/gui/glissando/Globe.*`, `LandOutlines.h`, `BorderLines.h`,
  and `prototype/globe/` generators).
- **Licensing.** Ragtime is MIT. The files above live under Glissando's
  `app/` (LGPL-2.1 directory) but were written in that project (check
  `git log` before porting a file: its authors should be Claude or Jeff);
  Jeff relicenses them as MIT here. Never port `FrameCodec`, anything
  from freedv-gui, or anything with other contributors' work. Andrew's
  one Glissando commit (58c58ab) touched only `FrameCodec` and
  `Data2GTransport`, which are not ported.
- Include every standard header you use (`<algorithm>` for `std::min`,
  and so on). Jeff builds with GCC 16 and `-Werror`; new code must be
  warning-free there. Check in the `gcc:16` Docker image.
- A button's menu drops from under it with `dropMenu` (`app/src/DropMenu.h`),
  never `button->PopupMenu(&menu, pos)`: under Wayland wxGTK measures a
  position from the parent window's corner for a widget with no window of
  its own (a button, a text box), so the menu opens somewhere else. A
  menu at the pointer passes `wxDefaultPosition` (Spud's PR #290).
- An update-UI handler that calls `Check()` must reach only items that can
  be ticked: wxWidgets 3.3 asserts (`IsCheckable()` in
  `Set3StateValue()`) on a plain item, and 3.2 says nothing, so CI won't
  catch it. Mind id ranges: one bound over a range takes every item whose
  id falls in it (the Spelling menu's Edit my words did, before #301).
- A dialog that picks a picture takes `PICK_PICTURE_STYLE` and a
  `PicturePreview` (`app/src/PicturePreview.h`). Without the style's
  `wxFD_PREVIEW`, wxWidgets 3.3 on GTK shows a GtkFileChooserNative and
  keeps the dialog that `GetHandle()` gives hidden, so anything we add to
  it is never seen; 3.2 as CI has it shows ours either way.
- Keep socket-free engines separate from wx, with unit tests under ctest,
  as Glissando's engines are. Fake hosts in tests; never a real
  `data2g-host` in CI.

## How Jeff works

- He merges PRs himself, sometimes within minutes. Check a PR's live
  state before pushing more to it; a push after a merge strands the work.
- PR descriptions open with a "Before:" paragraph and an "After:"
  paragraph, then "How".
- "Don't compile yet": hold builds and CI until he says the batch is
  done. "No CI" means `[skip ci]` commits, but never on a release PR.
- Lead with the answer, in plain words. He likes professor-style
  explanations of the maths.
- Don't comment on or push to other contributors' PRs unless Jeff asks.
  Andrew (arodland) is the Data2G author; his asks and answers go through
  Jeff.
