# Data2G as Ragtime meets it

What `data2g-host` does at the edges Ragtime touches, read from
Data2G's own docs and code at
[arodland/Data2G@13807c6](https://github.com/arodland/Data2G/tree/13807c6c4e51f57a29f034fd5bd38c8cccbfcb51)
(2026-10-25), so we stop guessing. It is a summary in our words, never
copied code (CLAUDE.md, "Data2G"). When Data2G moves on, read it again
and update this page, with the new commit. What Data2G PR #122 adds
(DISCONNECTED reasons, `TIMEOUT`, `TXPOWER`) was read at its head,
[843987e](https://github.com/arodland/Data2G/pull/122/commits/843987e),
on v0.3.0 (2026-10-26). The Hand ("Hands" below) was read where Data2G
PR #146 merged,
[e09e19d](https://github.com/arodland/Data2G/commit/e09e19d) (2026-11-11,
after v0.4.3; in v0.5.0), and its windows' timing again at v0.5.1,
[dc9a95a](https://github.com/arodland/Data2G/commit/dc9a95a)
(2026-11-15). The thresholds in `MODES` were read where
Data2G PR #186 merged,
[d23a62b](https://github.com/arodland/Data2G/commit/d23a62b) (2026-11-14,
after v0.5.0; in v0.5.1). The universal front (Data2G PR #378, "Fronts"
below), `REF ... LOST`, `HAND OVERHEAR`, one key-up for queued bursts
and `TXPOWER`'s new top were read at
[c25658d](https://github.com/arodland/Data2G/commit/c25658d)
(2026-12-01). The mode heard (Data2G PR #455, "The mode heard" below)
was read at its head,
[e2e9275](https://github.com/arodland/Data2G/pull/455/commits/e2e9275)
(2026-12-07), and merged unchanged on 2026-12-08, in v1.0.0-beta2.
`NEWER` and the status lines' grammar (Data2G PR #469, issue #468)
were read at master
[85d10fa](https://github.com/arodland/Data2G/commit/85d10fa)
(2026-12-10), after v1.0.0-beta2. RXFROM (Data2G PR #512, "The sender
heard" below), Hand calls (Data2G PR #506) and WIDE Hands (Data2G PR
#521, "Hand calls" and "WIDE Hands" below) were read at v1.0.0-beta4
(2026-12-17).

## Where to look in Data2G

- `README.md`, then `docs/ARCHITECTURE.md`: the map, Python beside C++.
- `docs/broadcast.md`: broadcast groups, the burst format and every
  `BCAST` command and status. The spec for our D2G traffic.
- `docs/arq.md`: connected sessions, the gear shifter, `CLEANTXBUFFER`.
- `data2g/host.py`'s module docstring: the command reference.
  `native/core/host/host.cpp` mirrors it.
- `data2g/kisslink.py`: how frames become bursts and come back out, and
  channel access (`data2g/arq/engine.py`, `_kiss_burst`).

Python (`data2g/`) is the normative reference. The programs operators
download are the C++/Qt port (`native/`): `data2g-host` (headless) and
`data2g-gui`, for Windows, macOS and Linux. Neither needs PyTorch. The
Python host needs only numpy and scipy; torch is for training.

## What the operator runs

- **Ports.** Commands on 8300 (CR-terminated lines, VARA style), the
  session's bytes on 8301, KISS on 8100. All are always on.
- **Rig.** The native host links Hamlib in. Its default rig is model 2,
  a client of rigctld at localhost:4532, so Ragtime's dial reads (`f`)
  share that rigctld. An operator who gives the host a serial rig
  directly has no rigctld for Ragtime to read. The host can poll the
  dial (`--rig-poll-interval`) but doesn't tell clients. With a rig
  model picked, PTT set to VOX still opens the rig's port (Hamlib with
  no PTT); only Rig **None** with PTT **None (VOX)** in the GUI, or
  `--no-rig`, leaves the radio alone. The host says `PTT ON` and
  `PTT OFF` to its command clients whether it keys anything or not,
  for a client that keys the rig itself, as Ragtime's "Key the rig
  when data2g-host keys" does (`Station::announce_ptt`; read at
  v1.0.0-beta3,
  [5bd22dd](https://github.com/arodland/Data2G/commit/5bd22dd)).
  README.md, "Sharing the radio with Data2G", gives the two setups.
- **Transmit level** is `--output-volume` (dB) at start. Since Data2G PR
  #122, `TXPOWER dB` changes it from the next audio block (with
  `DATA2G ON`), and it stays as set when the client goes.
- **Broadcast width** is fixed when the host starts: `--kiss-bw 2400` (the
  default) or `500`. `MODES` lists only the modes inside it, and
  `BCAST MODE` refuses the rest.
- **No sound card needed for a bench.** `--audio-io pipe:IN,OUT` reads
  and writes raw 8 kHz audio on files or fifos, so two hosts
  cross-connect through two `mkfifo` pipes.

## Commands Ragtime uses

| Command | Reply | What it does |
| --- | --- | --- |
| `MYCALL call` | `OK`, then `REGISTERED call` | |
| `LISTEN ON` / `OFF` | `OK` | Take calls or not |
| `BW500`, `BW1200`, `BW2300`, `BW2750` | `OK` | The **session** width cap only: 500, 1200 or 2400 Hz (`BW2750` is 2400). Broadcast width is `--kiss-bw`. Under PR #146 `BW` also sets the Hand channels ("Hands"). There is no 200 Hz cap; the 200 Hz modes sit inside 500 Hz |
| `CHAT ON` | `OK` | Sessions favour latency over throughput (`docs/arq.md`, "CHAT ON") |
| `DATA2G ON` | `OK` | `BUFFER` counts plainly, `CLEANTXBUFFER` reports host byte offsets, bytes written before `CONNECTED` are dropped. Off again when the client goes |
| `CONNECT from to`, `DISCONNECT`, `ABORT` | `OK` / `WRONG` | `ABORT` drops a session without the handshake, and also stops the transmitter at once and clears its queue (`Transmitter::abort`, broadcast bursts too); it answers `DISCONNECTED` (`DISCONNECTED ABORT` with `DATA2G ON`, PR #122) even with no session (read at v0.3.0, 6f0e72f). Ragtime's SWR trip uses it |
| `TIMEOUT [s]` | `TIMEOUT 300.0` / `OK` / `WRONG` | PR #122, with `DATA2G ON` (else `WRONG`). Bare: the link idle timeout in seconds. With any `s` > 0: sets it, for the session under way and the next. Back to the default when the client goes |
| `TXPOWER [dB]` | `TXPOWER -1.2` / `OK` / `WRONG` | PR #122, with `DATA2G ON` (else `WRONG`). Bare: the output volume. With `dB`, -60 to 0 (to 20 before Data2G c1a9f15; above 0 only clips): sets it (0 puts a burst's peak at full scale). Not reset when the client goes |
| `CLEANTXBUFFER [n]` | `CLEANTXBUFFER OK a b c` / `LATE` / `BUFFEREMPTY` / `FAILED` | Then `CLEANTXBUFFER SETTLED a b c [UNKNOWN]` (PROTOCOL.md, "Cuts") |
| `SN` | `SN snr` | The session partner's last burst, pilot S/N in 2500 Hz. `WRONG` before one |
| `VERSION` | `VERSION Data2G x.y.z` | No `OK` after it. `HostLink` asks once `DATA2G ON` is taken (`hostVersion`): Hand calls and WIDE Hands came in 1.0.0-beta4 (`link::versionTakesCalls`), and no other command says a host has them |
| `BCAST OPEN D2G FROM call` | `BCAST PORT n` | A KISS port for the group, each burst naming the sender. Only data2g-host has groups: another modem on the same ports answers `WRONG` (below) |
| `BCAST MODE n mode` | `OK` / `WRONG` | The port's transmit mode (below) |
| `MODES` | `MODE ...` lines, then `OK` | `MODE name width-Hz bytes-per-codeword max-codewords seconds-at-1 seconds-at-max`, narrowest first. Since PR #186, `CHANNELS awgn mpg mpp mpd` and one `THRESHOLD name dB...` per mode (same order, `-` for never reached) follow before `OK` |

Reports: `CONNECTED src dst bw`, `DISCONNECTED [reason [detail]]`
(below), `PTT ON|OFF`,
`BUSY ON|OFF`, `BUFFER n` (again every 30 s while not 0), `MODE submode`
(at a `PTT ON`, when the burst's mode differs from the last reported:
any burst the host keys, our session ACK bursts in `ack-*` modes
included, so a client takes the session's gear from the others;
`data2g/host.py` at 859724a),
`IAMALIVE` (every 60 s).

A modem that isn't Data2G but takes VARA-style commands and KISS on
the same ports (Mercury, for one) answers `DATA2G ON` and `BCAST OPEN`
with `WRONG`. Ragtime then sends no KISS commands (Mercury reads KISS
command `0x02`, KISS P, as VARA's raw data and keys the radio with it)
and broadcasts on port 0 with KISS without extensions instead
(`HostLink::plainKiss`, PROTOCOL.md "KISS without extensions"). A ragchew works there as here, over the
command and data ports. data2g-host never refuses `BCAST OPEN`, so
nothing changes on it.

Ion HF (jesseforkum/ion-hf) takes the same commands, groups included,
and `IONHF ON`, which is its `DATA2G ON`. Ragtime sends `IONHF ON`
after `CHAT ON` and waits for its answer before the rest of the
opening. Ion HF answers `OK` (`HostLink::ionhf`) and is sent no
`DATA2G ON`; any other host answers `WRONG` and is sent `DATA2G ON`
ahead of `LISTEN`, so data2g-host and Mercury have answered it before
the group opens, as they always did.

Broadcast statuses reach a client only once it has sent a `BCAST`
command:

- `BCAST n HEARD [call] snr`: a burst for our port, at its end. The call
  is there when the control decoded (we open with `FROM`). The S/N is
  always the last positional word (below). The burst's mode isn't given
  here; since Data2G PR #455 it comes on the KISS port ("The mode heard").
- `BCAST n LOST k`: frames of that burst lost. "At least": see Loss.
- `BCAST * MISSED submode n_cw [snr]`: a header with nothing else
  decoded. It may be another group's, and only outside a session.
- `BCAST n DROPPED k`: frames of ours thrown out unsent (port closed,
  or a frame too big for the mode). They get no ACKMODE ack.
- `BCAST n NEWER [call] snr [ver=N]` (Data2G PR #469, merged
  2026-12-10, after v1.0.0-beta2): a burst for our group in a later
  format this host can't read, with `ver` when its version is above the
  host's (none when the cause is a critical TLV it doesn't know). No
  frames follow. Ragtime counts the station as heard and puts a note in the
  Broadcast tab, once an hour a station, saying data2g-host needs
  updating (`BroadcastChat::noteNewer`).

The same change sets one grammar for all these lines, frozen with
Data2G 1.0 (its `docs/broadcast.md` §5): `BCAST <port|*>
<WORD> <positional words> [key=value ...]`. Positional words never
hold `=`; keys are `[a-z][a-z0-9_]*` and come after them, in any order;
a client ignores a word or a key it doesn't know. `Data2GLink`'s
`parseBcast` drops the keys before reading the line, so a key on
`HEARD`, `LOST`, `DROPPED` or `MISSED` changes nothing it reads, and an
unknown word (or `BCAST SOFT ...`) is Other. The bench's
`--status-keys` puts keys on its lines, and `--newer PCT` plays NEWER.
Only NEWER's `ver` is sent so far: Data2G keeps keys off `HEARD` until
a Ragtime release that reads its S/N as the last positional word is
out, which 0.6.0-beta is.

When our command connection closes, the host closes our ports, puts
port 0 back to its defaults, ends a session gracefully and stops
listening.

## Modes

At 13807c6 `MODES` lists 50 modes at `--kiss-bw 2400` (22 at 500): 200 Hz
`n4-*`, 500 Hz `n10-*` and the FSK modes `fsk16r25-*` and `fsk8r50-*`,
1200 Hz OFDM and the polar modes, `fsk32r62-*` at 2300 Hz, and 2400 Hz
`w48-*`. The polar modes (`polar-k96-f4`, `polar-k96-f8`,
`polar-k192-f8`, 10 and 22 bytes a codeword) are data modes that
`BCAST MODE` takes. The `ack-*` modes carry 4 bytes a codeword and are
for session acknowledgements. Since PR #186 `MODES` carries the S/N
thresholds of `data2g/codes_data/mode_thresholds.json` (GEARBOX.md);
an older host doesn't, and the gearshift falls back on the file.

## A broadcast burst

- One queue for every port. The next burst takes the first queued
  frame's port and mode, then every later frame of that port that fits.
- **The mode is read when the burst is built.** `BCAST MODE` changes the
  mode of frames still queued in the host, not only later ones. HostLink
  is safe: it changes the mode only when the host holds none of our
  frames.
- **Size.** The host aims at 12 s or less, but a burst grows to carry its
  first frame. Receivers take a burst up to 16 s, or longer only as far
  as one 256-byte frame needs (`KISS_FRAME_BYTES`, AX.25's PACLEN), with
  `MODES`' max-codewords as the limit. So 256 bytes is the frame size
  every data mode carries. A longer frame goes out in some modes, but a
  receiver only decodes headers announcing as many codewords as it takes,
  so a longer burst is lost to it.
  Ragtime's 255-byte frames fit every mode.
- **Layout.** Control codewords (a 1-byte header, the group and our call
  in 18 bytes), then the data: `[length, 2 bytes][frame]` back to back,
  zero padded. The receiver checks the control, then the data, under the
  group's key.
- **Broadcast v3** (Data2G PR #121, open at 68dbaea, not merged).
  Header version 3, and a v2 burst is skipped as another kind: v2 and v3
  hosts don't hear each other's broadcasts. Three changes:
  - Each frame is COBS-encoded (no zero byte left in it) and ended by a
    zero byte, back to back, zero padded. It takes at most
    `framed_len(n) = n + 2 + n // 254` bytes: n + 2 up to 253, as the
    length did, 258 for our 255-byte frames. A frame that would start a
    codeword, the data's first included, gets a zero byte before it, one
    byte more. A frame that fills k codewords is k × bytes-per-codeword
    − 3 bytes long (up to 253). Ragtime counts both
    (`link::framedBytes`, `link::burstDataBytes`); on a v2 host that is a
    byte a frame over.
  - `BCAST MODE n [AUTO] DUP mode` sends each control codeword twice,
    RV 0 then RV 1, and a receiver combines the pair when the first copy
    fails alone (about 3 dB on the control). Off by default; Ragtime
    doesn't send it.
  - Each data codeword's mask carries the slot the data began in, so a
    burst whose control was lost is found whatever the control's length.

## Loss

- The codeword is what's lost. A frame is lost if any codeword it touches
  fails.
- **v2 (13807c6): a lost length ends the burst.** The receiver walks the
  lengths. If the codeword holding a frame's length fails, it can't find
  the next frame, so every later frame in that burst is lost too, and
  `LOST` counts them as one. Ragtime's file pieces fill whole codewords
  (`Airtime`, `pieceFrameBytes`), so each frame's length opens a
  codeword, and losing that codeword loses the rest of the burst.
- **v3 (PR #121): a lost codeword loses the frames it touches.** A zero
  byte in a good codeword always ends a frame, so the receiver picks up
  at the next zero after a bad codeword. `LOST k` counts each run of
  frames between good zeros as one, so at least k frames were lost; with
  frames filling whole codewords, as our pieces do, k is exact. A frame's
  start is known only from the zero before it. That is why a frame
  starting a codeword gets a zero of its own there: without it (as at
  d7d2b80), the zero would be the codeword before's last byte, and a
  frame all of whose bytes arrived would be lost with that codeword. The
  team asked for it in its review, and 68dbaea added it.
- **Control lost.** v2 tries the first data codeword under each open
  port's key. v3 looks only when slot 0 didn't decode at all (a slot 0
  that decoded but isn't a broadcast control is some other burst), then
  probes slots 1 to 8, and believes one slot alone only where v2 would
  have. Either way the burst arrives with no call on
  `HEARD`, and Ragtime then leaves its S/N out of the path's.
- No resends at this layer. `docs/broadcast.md` lists incremental
  redundancy across broadcast bursts as not done: our parity (PROTOCOL.md,
  "Parity") is the repair.

## Fronts

Since Data2G PR #378 (merged 2026-11-30, `docs/universal-front.md`)
every HF burst starts with a front: a short FSK pattern from a fixed
family, inside the middle 500 Hz, that tells a listener a burst starts
there and what kind it is. Idle listening matches those few patterns
instead of every band's preamble and every FSK grid. FM has none.

- **OFDM** (`n4`, `n10`, `w`, `w48`): 0.32 s (8 tones 50 Hz apart),
  naming the sync band, ahead of the burst as before.
- **`fsk32r62`**: the same kind of 0.32 s front in place of its own
  opening block.
- **The floor modes** (`fsk16r25`, `fsk8r50`, `fsk8w50`): a 0.64 s
  pattern on 16 tones and a 12-bit floor header, 1.6 s in all, in place
  of the burst's own sync, header copies and mid block. A burst sent
  with `BCAST MODE n DUP mode` also carries the pattern reversed and the
  header again 2.48 s in: 1.6 s more.
- **What Ragtime sees.** `MODES`' seconds-at-1 and seconds-at-max
  include the front (`arq/modes.py` `burst_seconds`), so Ragtime's
  airtimes, listening windows and file estimates follow by themselves.
  Broadcast bursts always carry one. Sessions may drop the OFDM fronts
  between two hosts that both allow it (CAP_NOFRONT, the host's "Drop
  fronts in sessions", on by default); no command shows or sets it.
- **Late listeners.** A floor burst sent without DUP is lost to a
  station that starts hearing it 0.5 s or more after it began (before
  fronts, up to 2 s); one with DUP is read from its second pattern up
  to 2 s in.
- **Each burst pays its own.** Frames the host packs into one burst
  share a front; bursts sent back to back on one key-up each have one.

## Channel access

- A burst queued while the channel is free goes at once.
- One queued while a burst is being received waits. After that it takes
  each slot with probability (P + 1)/256: P is 63 by default (25%), the
  slot at least 1 s. A client may set P (KISS command 2) and lengthen the
  slot (KISS command 3, in 10 ms units). P is the host's, for every
  client. Ragtime 0.1 sets neither; PR #64 sends P = 191 (75% a slot).
- The hold follows a burst being received, from its preamble on. The
  `BUSY` the host reports is that, held only while the burst's pilots
  check out or energy is 3 dB over the noise floor.
- Since `--busy-sense` (on for HF), the hold and `BUSY` also follow a
  Data2G burst on the air whose start the host missed (its pilots or its
  FSK tones), ending 2 to 3 s after it.
- After 60 s of unbroken busy (`--kiss-busy-limit`) a burst goes anyway.
- Bursts queued together go back to back on one key-up, and each frame's
  ack comes when the last has gone; while a `HAND LISTEN` waits, each
  burst goes alone. Ragtime hands the host one burst at a time.
- Broadcast bursts go only while no session is under way.

## Sessions

- A station already in a session, or not listening, refuses a `CONNECT`
  at once with a NAK (busy, not listening, wrong version, refused), and
  the caller stops dialing.
- **Why a session ended** (PR #122, with `DATA2G ON`): `DISCONNECTED`
  then a reason word, and detail words for some. `CLIENT` (our
  `DISCONNECT`, or the client went), `IDLE` (the idle timeout), `PEER`
  (the far end's DISC: its operator, or its host's idle timeout),
  `ABORT`, `LINK_LOST` (nothing heard for 90 s), `LINK_FAILED why`
  (`no progress`, `link lost`, `protocol: ...`), `NO_ANSWER`,
  `PEER_RECONNECTED` (the partner called again), and the far end's
  refusals: `BUSY`, `VERSION`, `NOT_LISTENING`, `REFUSED` (an unknown
  NAK: `REFUSED reason n`). `CLIENT` and `IDLE` end in `unconfirmed`
  when the DISC was never acknowledged. Without `DATA2G ON`, or from a
  host before it, a bare `DISCONNECTED`, and Ragtime guesses as before
  (`SessionChat`).
- **One host, many clients.** The command port takes any number of
  clients, every one hears each `CONNECTED`, and any one's `DISCONNECT`
  ends the session (`CLIENT`). A VARA client left running on the same
  host, such as Pat listening for Winlink, answers a ragchew too, finds
  no Winlink in it and hangs up as soon as the Hellos have crossed
  (KC2G calling AG7EW, 2026-11-10). Ragtime can't see the other client,
  but a `CLIENT` it never asked for says so ("Another program on
  data2g-host ended the session", `SessionChat::Ending::ClosedHere`).
- A caller who dials again while its old session is still up replaces
  that session.
- The answering side takes the smaller of the two width caps.
- **An idle session is hung up.** With no data either way for 5 minutes
  (`IDLE_CLOSE_S`), or what `TIMEOUT` set, the host disconnects on its
  own (`IDLE` here, `PEER` at the far end). Each host runs its own timer,
  so a longer one keeps a quiet session up only when both ends set it.
  Ragtime sets a day (`HostLink::RAGCHEW_IDLE_TIMEOUT_S`), so a ragchew
  between two Ragtimes ends only on Leave; a far end on another client
  still hangs up after its own. A host before PR #122 can't be told:
  Ragtime then says so from the quiet ("data2g-host closed the quiet
  session", `SessionChat::HOST_IDLE_CLOSE_MS`) rather than "Link lost".
  While idle,
  the caller polls every 15 to 30 s (`KEEPALIVE_S`). With nothing heard
  from the partner for 90 s (`LINK_LOST_S`) the session is lost.

## The mode heard

Data2G PR #455 (merged 2026-12-08, in v1.0.0-beta2; issue #454) tells a KISS
client the mode each heard burst came in, which `BCAST HEARD` never
says. The host knows it (the burst header carries the submode, as
`MISSED` shows), and `docs/broadcast.md` §5 has the details:

- A client asks with SetHardware `RXMODE ON` on any port (`RXMODE OFF`
  stops it), per connection, read as `REFS ON` is: exactly the two
  words, case folded. As hex: `C0 06 52 58 4D 4F 44 45 20 4F 4E C0`.
- Each burst with a frame for a KISS port then sends that client an
  RXMODE frame ahead of its frames: SetHardware on port 0, subcommand
  byte `0x12`, then the ASCII text `RXMODE mode`, the mode named as
  `MODES` names it. Every frame up to the next RXMODE frame came in it.
- With `REFS ON` too: the burst's REF frame, then its RXMODE frame,
  then its frames. Bursts with no frame for us (ARQ, CQ, another
  group's, or every frame lost) send none.
- A later host may add words after the mode: a client reads the second
  word and skips the rest.
- A host without it logs `RXMODE ON` as a SetHardware it doesn't know,
  and its client never gets an RXMODE frame.

Ragtime sends `RXMODE ON` beside `REFS ON` once `BCAST PORT` comes
(`link::kissEncodeRxMode`). `HostLink` keeps the mode of the last RXMODE
frame, clears it at each REF frame (so a burst from a host that sent no
RXMODE never takes the one before's), and puts it on each Heard event
(`Event::rxMode`). `BroadcastChat` gives it to the rows that burst
makes: a line, a Ping, a roll call heard. Session bursts aren't KISS,
so a ragchew partner's gear stays unknown, and a line rebuilt from
parity came in no burst of its own, so it has none either. The path log
keeps no mode for a broadcast heard yet: the `HEARD` line comes on the
command port and the frames on the KISS port, in no fixed order.

## The sender heard

Data2G PR #512 (merged 2026-12-17, in v1.0.0-beta4; issue #509) names
the sender of each heard burst on the KISS port, beside its frames, as
RXMODE names its mode. `docs/broadcast.md` §5 has the details:

- A client asks with SetHardware `RXFROM ON` on any port (`RXFROM OFF`
  stops it), per connection. As hex: `C0 06 52 58 46 52 4F 4D 20 4F 4E C0`.
- Each burst with a frame for that client's group port then sends an
  RXFROM frame ahead of its frames: SetHardware on port 0, subcommand
  `0x13`, then the ASCII text `RXFROM call`, the sender as the burst's
  control names it. `RXFROM` alone when the control named no sender or
  was lost and the data still decoded under the group's key.
- It comes after the burst's REF and RXMODE frames.
- A host without it logs `RXFROM ON` as a SetHardware it doesn't know.

Ragtime sends `RXFROM ON` beside `RXMODE ON` (`link::kissEncodeRxFrom`).
`HostLink` keeps the sender of the last RXFROM frame, clears it at each
REF frame, and puts it on each Heard event (`Event::rxFrom`: the call,
empty for `RXFROM` alone, unset from a host that never sends one).
Ragtime's own records carry their sender's callsign, as every record
must (a frame whose burst lost its header still names its sender, and
seals cover the callsign), so RXFROM is used only for plain text
(PROTOCOL.md "Plain text"): a line's sender is the call RXFROM names,
not one guessed from a `BCAST HEARD` within 500 ms, which an older
host still gets.

## Hands

Data2G PR #146 (merged at e09e19d, 2026-11-11) adds the Hand, the D2G
net's show of hands. Ragtime's check-in uses it to call the roll (PROTOCOL.md, "Roll
calls"). Its
design is in Data2G's `docs/hand-burst.md`, the commands in `docs/arq.md`
§9, the KISS side in `docs/broadcast.md` §5, the waveform in
`data2g/hand.py`.

- **What a Hand is.** 63 bits in one of 40 channels, 6.25 Hz 8-FSK with
  a constant envelope, 60 Hz apart round 1500 Hz, 10.56 s long. Channels
  are numbered from the centre out: 0 at 1470 Hz, 1 at 1530, 2 at 1410
  (`link::handChannelHz`). Only the channels inside the host's width
  are taken, set by the client's `BW` alone (`--kiss-bw` is for KISS
  clients and doesn't apply, since 0f277ab): 8 at 500 Hz, 20 at 1200,
  40 at 2400 (`link::handChannelsWithin`, and `HostLink::handChannels`:
  8 with the narrow setting's BW500, else 40). `BW` is the host's, not
  the client's: another command client sending one changes it. A CRC-16 seeded with an 8-bit tag and the channel
  rides under the polar code, so a Hand can't answer another net's call
  or land a channel over. Data2G measures 90% decoded at -19.2 dB in
  noise and -13.8 to -16.3 dB on fading paths.
- **References.** Every burst the host hears becomes one: `REF id end
  offset snr` (id counting up from 1, the last 64 usable; end in host
  seconds on the sound card's clock; offset the measured frequency
  offset, Hz; snr the pilot SNR) on the command port. Since Data2G
  554c149 (2026-11-16) a burst whose header was heard but not its data
  gets one too, with `LOST` after it and an snr from its power alone,
  and an snr nothing measured is `nan`; `Data2GLink` reads both
  (`HandRef::lost`, a NaN snr). They go to a client that
  sent `DATA2G ON` or a `HAND` command. The command port can't say which
  KISS frames it belongs to, so SETHARDWARE `REFS ON` on the KISS port
  (`C0 06 "REFS ON" C0`, per connection) has the same line come there as
  a REF frame (SETHARDWARE, subcommand `0x11`, then the text) ahead of
  that burst's frames. `HostLink` sends `REFS ON` once `BCAST PORT` comes,
  and each `Heard` frame carries its burst's reference; a host from
  before the PR logs a warning and ignores it.
- **`HAND SEND ref tag d channel hex16`.** Answers burst `ref` with a
  Hand `d` seconds after its end (0 < d < 30), shifted by its offset, so
  it lands in its channel as net control hears it. WRONG for a gone
  ref, bad numbers, a channel past the width, a slot already past or a
  Hand already waiting. Then `HAND SENT c` as it keys, or `HAND DROPPED
  c` if the radio was busy more than 0.5 s past the slot.
- **`HAND LISTEN d tag ack channel...`.** Net control's window: `d`
  seconds (1 <= d < 30) after the end of the burst carrying the KISS
  frame sent with ACKMODE tag `ack` (4 hex digits), 10.56 s plus 0.6 s
  either side. Each Hand decoded comes as `HAND c hex16 snr dt` (dt its
  lateness, ms), then `HAND SHORT ms` if our own burst ran into the
  window's head, then `HAND END`. Send it before the burst's frames:
  `HostLink` holds the burst until the host's OK (`handListen`).
- **An armed window gives up** with a bare `HAND END`, the same line a
  window's end gets, once 30 s have passed since `HAND LISTEN` and its
  burst hasn't ended (`HAND_ARM_EXPIRE_S` in `native/core/arq/engine.cpp`
  and `data2g/arq/engine.py`; the host counts only while it isn't
  transmitting). A burst that waits behind someone else's, or a ragchew,
  loses its window that way. `HostLink` tells the two apart: a `HAND END`
  while the burst is still the host's arms the window again with the
  same frame named (up to `HAND_REARMS` times), and one that comes
  sooner after the burst went than the delay and the Hand less the
  search, with no `HAND` line before it, is `HandLost`, as is a refused
  rearm. Jeff's roll call of 2026-11-15 01:36 UTC ended that way 1.1 s
  after its burst, and used to read "no Hands heard". Data2G PR #201
  (merged at fc69e77 on 2026-11-15, in no release yet) has the expiry
  say `HAND END EXPIRED`, which `Data2GLink` reads as `HandExpired`: no
  timing guess then.
- **Timing on the air.** Data2G's `docs/hand-burst.md` (§1) says each
  host starts a Hand's audio early by its own PTT and output latency, so
  the RF lands on time. At v0.5.1 neither end does: `Engine::hand_send`
  starts the Hand's audio at the reference's end plus d (less the PTT
  delay, sent as silence), and `HAND LISTEN`'s window is timed from the
  sample where the engine finished the burst (its ACKMODE ack), while the
  transmit thread keys, leads the card by `--tx-lead-ms` (100 ms) and
  drains the card's output latency after it. In Jeff's flight log
  (2026-11-08 to 15, 139 bursts) PTT OFF follows the ack by 0.64 s
  (median), and his one Hand keyed 0.56 s longer than its 10.56 s. So
  net control's burst leaves the air about half a second after its
  window's clock starts, and the answer leaves its station about as
  late again: a Hand reaches net control about a second late, past the
  ±0.6 s search. None of his eight roll calls on the air (2026-11-13 to
  15) decoded a Hand. Andrew's fix, Data2G PR #201 (issue #200, merged
  at fc69e77 on 2026-11-15, in no release yet), has the native transmit
  thread measure each burst's lag (engine clock to the card: the capture
  backlog, the queued lead, the card's output latency), average it (0.7
  old, 0.3 new), start a Hand that much early and open a `HAND LISTEN`
  window that much late, at the burst's end on air; the Python host uses
  lead plus output latency. Ragtime's delays stay as they are. `HAND
  c`'s dt shows what is left once Hands decode.
- **`HAND CANCEL`** stops a waiting Hand and any window, always OK. A
  command client that leaves cancels its own.
- **`HAND OVERHEAR ref d channel...`** (Data2G 554c149): a bystander's
  window, `d` seconds after heard burst `ref` ends, whatever its tag, so
  a station that didn't open the window can hear the Hands in it.
  Ragtime doesn't use it yet.
- **Holds.** While a Hand waits or a window is open the host starts no
  CQ, broadcast, ID or KISS burst of its own; session bursts still go
  (`Engine::process` at d4d2db5: `session_->poll` ignores `hand_hold_`).
  So broadcasts queue behind a round, for at most about 42 s, and a
  window opened from a ragchew is keyed over by the session's own
  bursts, ours and the partner's: Ragtime opens none then (no roll call,
  no SealRound, no plugin window). A second `HAND LISTEN` while the
  first window still owes its `HAND END` is WRONG (`Engine::hand_listen`:
  "a Hand window is already waiting"), so `HostLink` holds a burst with a
  window until the window before it has ended. Nothing holds a host for
  another station's window, which it can't see: Ragtime holds its own
  bursts for one it heard (`HostLink::holdForHands`), but a burst
  already handed to the host goes when the host likes.
- **Numbers** are strict: digits only, and the delay digits and a point
  (`link::handDelayText`), never an exponent or a comma.
- **Does this host do Hands?** No command says outright, but `HAND
  CANCEL` comes close: always OK at a host that does Hands (`host.py`
  and the native `host.cpp`, read at v1.0.0-beta1), and WRONG, an
  unknown command, at one from before the PR. So once `DATA2G ON` is
  taken `HostLink` sends it, with no Hand or window of ours to stop
  (issue #263: until then Ragtime waited for a reference, so a fresh
  start on a quiet band sent its check-ins as plain Hellos).
  `HostLink::handsSeen` is that OK or a REF line or frame for any burst
  decoded; `handsMissing` is the WRONG with no REF since. The host's
  cancel is the whole engine's, not one client's, so it would stop a
  window another command client of the same host had open; Ragtime is
  normally the host's only one. Until either answer, and with the
  WRONG, a check-in goes as a plain Hello, with a row that says why;
  with no command port or no D2G group the row says that instead.

Not in it, from our review (2026-11-09): the 10-minute forced CW ID
still ignores the Hand's holds (`CW_FORCE_S` in `data2g/arq/engine.py`
at e09e19d), and `TXPOWER` still isn't reset
when the client goes. `docs/hand-burst.md` recommends a callsign in the
payload, which Jeff has decided for Ragtime (2026-11-08).

## Hand calls

Data2G PR #506 (issue #504, merged 2026-12-17, in v1.0.0-beta4; its
`docs/arq.md` §9 and `docs/hand-burst.md`, "Hand calls: opening a
round", and `data2g/handcall.py`) lets a client open a round of Hands
with a burst made for it, in place of a frame of its own under `HAND
LISTEN`. The call is the floor head with header mode 14 and the Hand's
polar code: 63 bits and a CRC-16 holding the caller's callsign, the
tag, the delay, the channel count and 16 bits of the client's own. HF
only.

- **`HAND CALL d tag n client FAST|NORMAL|DUP [WIDE]`.** Sends a call and
  arms the window it asks for: channels 0 to n - 1 (1 to 40, or 1 to 20
  WIDE, within the `BW` width), `d` seconds after the call's own end (1
  to 15.5, sent to the nearest 0.5). `client` is 0 to 65535 and the host
  never reads it. The form is the caller's: FAST 3.24 s (162 coded
  bits), NORMAL 4.84 s (324), DUP 6.44 s (324 and a second head 2.48 s
  in). Data2G's 10% failure points on mid-latitude fading (mpg) are -5.5,
  -6.3 and -9.6 dB, against -4.6 for one codeword of `fsk16r25-r1/3`
  (14.8 s) and -9.6 for that burst with its control sent twice (20 s).
  The call goes when a broadcast burst could, ahead of the KISS frames
  queued: `OK`, then `HAND CALLED` as it keys, then the window's lines
  as for `HAND LISTEN`, or `HAND END EXPIRED` if it found no gap in
  30 s. One window at a time: `WRONG` while a listen or a call is armed
  or open, and a `HAND LISTEN` is `WRONG` while a call is. `WRONG` too
  for bad numbers, on FM, for a `MYCALL` the call can't carry, and from
  a host before calls. `HAND CANCEL` stops a call not yet gone.
  `HostLink::handCall` queues it as a burst with no frames (`Burst`
  Sending at the `OK`, Sent at `HAND CALLED`, `HandCalled`); a `WRONG`
  comes as `Refused` with the line, and `takesCalls()` turns false for
  the rest of the link.
- **A call heard** is a `REF` like any burst's (its end the call's end)
  and then `CALL id call tag d n client`, with ` WIDE` at the end when it
  asks for WIDE Hands. `call` is the sender's callsign when standard (one
  or two letters or digits, a digit, one to three letters), else `#` and
  six hex digits, the top 22 bits of SHA-256 over it: the same hash a
  Ragtime Hand carries (`protocol::handCallHash`), which `BroadcastChat`
  puts back to a call it has heard. Answer with `HAND SEND id tag d`,
  `WIDE` if it says so. A call that failed its CRC is a `REF ... LOST`
  alone. `HostLink` gives `CallHeard` with the call and the `REF` before
  it (its S/N NaN if that `REF` wasn't seen).
- **Holds.** From a `CALL` until its window is over (d + 11.16 s after
  its end, 26.7 s at most) the host starts no CQ, broadcast, ID or KISS
  burst of its own, `HAND CANCEL` or not; session bursts and its own
  `HAND SEND` still go. Ragtime holds its queue the same way
  (`Seals::heardHandWindow`). A host before calls holds `BUSY` by the
  call's energy and prints nothing.
- **What Ragtime uses it for.** Roll calls, where every Ragtime heard
  lately says in its Hello that its host hears calls (PROTOCOL.md,
  "Roll calls"). Ragtime's 16 bits are a kind (4) and a round (12).

## WIDE Hands

Data2G PR #521 (issue #505, merged 2026-12-17, in v1.0.0-beta4; its
`docs/hand-burst.md`, "WIDE Hands") gives a second form of Hand for fast
fading: 8 tones 12.5 Hz apart, twice the other's spacing, the same
10.56 s, the same 79 bits coded into 324 bits instead of 162, the same
tags and timing. A channel is 100 Hz wide on a 120 Hz pitch, numbered
from the centre out (0 at 1440 Hz, 1 at 1560, 2 at 1320): 20 of them, 4
within 500 Hz and 10 within 1200 (`link::wideHandChannelsWithin`,
`HostLink::wideHandChannels`: 4 with the narrow setting, else 20).
Data2G measures it about 0.8 dB worse on noise alone, as good or better
on ordinary fading, about -15 dB at 10 Hz Doppler spread and -7.7 dB at
30 Hz, where the other never decodes.

`WIDE` as the last word of `HAND SEND`, `HAND LISTEN`, `HAND OVERHEAR`
and `HAND CALL` picks it. Every station of a round uses the same form: a
Hand of the other form isn't decoded. `WRONG` on FM and from a host
before it. Ragtime asks for WIDE Hands only on a roll call by call
(PROTOCOL.md, "Roll calls"), and answers WIDE when a call asks.

## Not in Data2G yet (asks)

- `TXPOWER` back to the station's own level when the client goes, as
  `TIMEOUT` is (asked in the PR #122 review), so a Ragtime that quits
  doesn't leave the next client a level it set.
- A dial report from the host's own rig control.
- A 200 Hz session cap.
- The 10-minute forced CW ID made to wait for a Hand or an open window
  (PR #146 merged without it).
- A note when a v2 broadcast is heard by a v3 host, so an operator knows
  to update.
