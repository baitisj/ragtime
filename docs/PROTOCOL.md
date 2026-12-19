# Ragtime protocol, version 0

This is what Ragtime puts on the air through data2g-host: the records,
how they are packed into broadcast frames and into a session's byte
stream, how they are numbered and named, and how text is coded. The code
that implements it is `core/src/protocol/` (records, frames, streams),
`core/src/text/` (the text table), `core/src/link/` (the host's ports)
and `core/src/files/SessionFiles.cpp` (files in a session). Where this
document and the code disagree, fix whichever is wrong in the same PR.

Version 0 is new. It shares nothing with Glissando's frames, and the two
programs don't read each other: Ragtime opens the broadcast group `D2G`,
never `GLISS`.

## The rules it keeps

- **Every record names its sender.** Each one carries the sender's
  callsign, a sequence number and the time, so a listener who fades in
  mid-stream knows who it is hearing. There are no session tags in place
  of callsigns.
- **No frame is ever all zeros.** A frame of zeros passes Data2G's CRC,
  so every frame and every session stream opens with the byte `0xA0`.
- **Signed, never secret.** Nothing is encrypted (Part 97,
  97.113(a)(4)). The text table is published here and is lossless, so it
  hides nothing. Signatures come in Stage 2; the seal already has their
  place (a signature at its end, flag bit 1) and the root they will sign.
- **What is hashed is what was typed.** Digests cover the exact UTF-8
  bytes typed, with no Unicode normalisation or line-ending changes, and
  never the coded bits, so a new text table never changes a digest.
- **300 KB at most** for any file over HF.

## Where records travel

data2g-host has three TCP ports ([`DATA2G.md`](DATA2G.md) sums up its
commands and reports, read from Data2G's source):

| Port | Default | Carries |
| --- | --- | --- |
| KISS | 8100 | Broadcast frames on the `D2G` group's KISS port, sent as ACKMODE frames so the host reports each one sent |
| Commands | 8300 | `MYCALL`, `LISTEN`, `BW500`/`BW2300`, `BCAST OPEN D2G FROM <call>`, `MODES`, `BCAST MODE`, `CONNECT`, `DISCONNECT`, `ABORT`, and the host's reports |
| Session data | 8301 (commands + 1) | A session's byte stream, both ways, once `CONNECTED` |

**A broadcast frame** is the byte `0xA0` followed by whole records, as
many as fit. In version 0 a frame is at most 255 bytes. Data2G sizes
every data mode's receiver for one 256-byte KISS frame; a longer one
fits only some modes (`docs/DATA2G.md`, "A broadcast burst"). Frames
aren't padded: Data2G marks where each frame ends (a 2-byte length, or
from broadcast v3 COBS and a zero byte), so the frame ends at its last
byte. A record never spans two frames.

**A session stream** is the byte `0xA0`, then a Hello, then any records,
back to back, for as long as the session lasts. Each session starts a
fresh stream in each direction.

The top nibble of `0xA0` says Ragtime, and the bottom one the protocol
version, so a version 1 frame opens with `0xA1`. A receiver drops a frame
whose first byte it doesn't know, unless it reads as plain text (below).

### Plain text

`0xA0` is never the first byte of UTF-8 text, so the first byte tells a
Ragtime stream or frame from one sent by a terminal or another chat
client on the same host (issue #274). Ragtime shows such text and never
reads it as records:

- **A session stream** whose first byte isn't `0xA0` is plain text for
  the rest of the session. Its bytes are cut into lines at LF, CR LF or
  a lone CR, at 1,024 bytes for a line that runs on (between
  characters), or after 2 s with nothing more; each run of bytes that
  isn't UTF-8 becomes one U+FFFD, control characters other than tab are
  dropped, and blank lines are skipped. Each line is a message from the
  far end, marked plain text. A stream whose first 64 bytes (or first
  line, if shorter) are more than a quarter control bytes or bytes that
  aren't UTF-8 is binary: one row says so, and nothing of it is shown.
- To a plain far end, what the operator types goes as its UTF-8 bytes
  and an LF, each line break in it an LF, with no record around it. It
  is Delivered by the `BUFFER` count as any message is. Nothing else of
  Ragtime's goes: no files (an offer ends at once, "takes no files"),
  reactions, plugins' records, cuts or farewell; Leave sends
  `DISCONNECT` once the host has read what was typed.
- Our own `0xA0` and Hello still open every session: a plain far end
  sees those few bytes once, at the start.
- **A broadcast frame** that isn't Ragtime's is shown as plain text if
  all of it is UTF-8, something in it is readable, and no more than one
  byte in ten is a control character other than tab, CR or LF; one
  line per line in it. Its sender is the call of the host's `BCAST
  <port> HEARD <call>` that comes within 500 ms of it, before or after
  (the host tells of a burst on both ports at once), or unknown. Other
  frames are still dropped. Nothing is sent in plain text on D2G.

### KISS without extensions

A KISS modem that isn't Data2G (Mercury, say) answers `BCAST OPEN` with
`WRONG`: it has none of Data2G's extensions to KISS, no groups, no
ACKMODE and no `MODES` list, and its frames are its own size (Mercury's
are its listen mode's frame less 3 bytes; in DATAC3, 123). The station
then broadcasts on the modem's KISS port 0 itself, and sends no KISS
commands there: Mercury takes command `0x02` (KISS P) for VARA's raw data
and transmits it.

Each broadcast frame (above, up to 255 bytes) goes as 1 to 15 KISS data
frames (`0x00`, port 0), **segments**, each at most the modem's frame
size as the operator sets it (Settings > Station, 120 bytes by default):

| Bytes | Field | Meaning |
| --- | --- | --- |
| 0 | frame number | counts up for each frame the station sends, wrapping at 256 |
| 1 | index, count | high nibble: this segment, from 0; low nibble: how many, 1 to 15 |
| 2- | data | the frame's next bytes |

The data of all the segments in order is the frame, cut into equal
pieces of the segment size less 2, the last shorter. A receiver puts
segments with the same number and count together, in any order, for up
to a minute: a frame missing a segment is lost, as a D2G frame is with
any of its codewords. A segment heard twice before its frame is whole
starts that frame again. There is no marker and no check of Ragtime's
own at this layer: the modem checks its own frames, and a frame that
doesn't open with `0xA1` is dropped like any other (above), which is
what becomes of other traffic on port 0. The header is never all zero,
so no segment is either.

A burst is **Sent** at the first `PTT OFF` after a `PTT ON` that came once
it was written, or, from a modem that never says PTT, once its airtime
and 10 s more have passed; **Not sent** as on data2g-host. The station
lists one mode, `kiss`: a segment's data bytes a codeword and the
segment's seconds (Settings > Station, 4 s by default) each, so seal
windows, repairs and file estimates come out in the modem's airtime. It
never sends `BCAST MODE`, has no gearshift, and has no Hands, so a check-in
calls no roll call and a seal opens no Hand window. Only stations on the
same kind of modem hear each other.

## Records

Every record has the same outline:

| Field | Bytes | Meaning |
| --- | --- | --- |
| type | 1 | Below. 0 is never a type |
| length | 1 or 2 | The bytes after this field, as an unsigned LEB128: 7 bits a byte, least significant group first, the top bit set on every byte but the last. At most 2 bytes in v0, so a record holds at most 16,383 bytes after its length |
| callsign | 2 to 8 | The sender, packed (Fields, below) |
| seq | 3 | The sequence number (Sequence numbers, below) |
| time | 4 | When it was made, in Unix seconds, UTC |
| body | the rest | By type |

The header (callsign, seq and time) is at least 9 bytes; for a
five-character call it is 11, and the outline with its type and length
is 13.

All numbers are big-endian (most significant byte first), except the
length.

### Types

| Type | Name | Body | Is an item? |
| --- | --- | --- | --- |
| `0x01` | Hello | version, flags, takes, [locator, [software, [apps]]] | no |
| `0x02` | Status | state, [partner or frequency, width] | no |
| `0x03` | RollCall | round, delay, channels, count, in | no |
| `0x10` | Text | flags, [to], text | **yes** |
| `0x11` | Ack | to, item | no |
| `0x12` | Ping | to, number, mode | no |
| `0x13` | Pong | to, number, S/N | no |
| `0x14` | Reaction | to, item, reaction | no |
| `0x20` | FileOffer | size, digest, name | **yes** |
| `0x21` | FileAnswer | offer, answer, [from] | no |
| `0x22` | FileData | offset, bytes | part of its offer |
| `0x23` | FileSaved | offer | no |
| `0x24` | FileCancel | offer, reason | no |
| `0x30` | FileAnnounce | size, piece size, digest, name | **yes** |
| `0x31` | FilePiece | index, bytes | part of its announce |
| `0x40` | Seal | number, flags, first item, count, root, tags, [round], [apps], [vouches], [later], [signature] | no |
| `0x42` | RepairRefused | seal, reason, count, files | no |
| `0x43` | RepairRequest | to, seal, seal digest, flags, items, items wanted, files | no |
| `0x44` | ItemParity | seal, count, items, index, bytes | no |
| `0x50` | App | app, flags, [to], [notice], [hands], data | no |

`0x41` was Ragtime 0.1's RepairRequest, which listed the pieces missing.
It is retired: a newer station skips it as a type it doesn't know, and
0.1 skips `0x43` and `0x44` the same way. So 0.1 and newer stations
still chat, but can't repair each other. `0x45` was 0.4's SealRound,
beside a Seal; the Seal carries its round itself now, and `0x45` is
skipped the same way. Seals changed shape after 0.4 (below), so 0.4 and
later stations chat but don't repair each other.

Square brackets mark optional trailing fields: a record may end before
them.

**Hello** (`0x01`) opens every session stream, and may go in a broadcast
frame as a check-in.

| Field | Bytes | Meaning |
| --- | --- | --- |
| version | 1 | The protocol version the sender speaks: 0 |
| flags | 1 | Bit 0: accepts sessions. Bit 1: automatic (nobody at the controls; Stage 2 gives it its rules). Other bits 0 |
| takes | 1 | The records the sender takes. Bit 0: Text and Ack. Bit 1: Status. Bit 2: session files (FileOffer to FileCancel). Bit 3: broadcast files (FileAnnounce, FilePiece). Bit 4: Seal, RepairRequest, RepairRefused and ItemParity. Bit 5: Ping and Pong (0.2.0 on). Bit 6: Reaction (0.2.0 on). Version 0 sends `0x7F`, and sent `0x1F` before 0.2.0 |
| locator | 4, optional | Maidenhead, packed (Fields); 0 for none |
| software | 1 + n, optional | A short string, at most 64 bytes, such as `Ragtime 0.1.0` |
| apps | 1 + 2n, optional | The plugins running here: a count, at most 16, then each one's app number (2 bytes; Apps, below). Sent only when there is one, with software before it (empty if need be) |

A station never offers a file to one whose Hello lacks bit 2 of takes;
the file ends Not taken.

**RollCall** (`0x03`) asks every Ragtime that hears it to check in by
Hand (Roll calls, below). It goes alone in its frame; Ragtime 0.4 and
earlier sent it beside the sender's Hello.

| Field | Bytes | Meaning |
| --- | --- | --- |
| round | 2 | The sender's own number for this roll call, never 0 |
| delay | 1 | Tenths of a second from the burst's end to the Hands: 30 (3.0 s), never 0 |
| channels | 1 | The window's channels: the first so many, 8, 20 or 40 |
| count | 1 | How many follow, at most 64 |
| in | 2 each | The 16-bit roll call hash of each station already in. Ragtime sends none and ignores any since 2026-11-15 (Roll calls) |

A later version may add fields after them; a reader skips what it
doesn't know.

**Status** (`0x02`): state, 1 byte (0 QRV, available; 1 QRL, in a
session; 2 QRT, closing down; 3 QSY, moving to another frequency), then
optionally the partner's callsign when QRL. A QSY carries the new dial
frequency (USB) in Hz, 4 bytes, then the 500 Hz switch there, 1 byte
(0 not said, 1 on, 2 off); a QSY with no frequency is malformed, and a
reader skips anything after the width.

A QRL goes as a session starts and a QRV as it ends. A QRT goes when
Ragtime closes, if the operator says Yes when asked (Settings > Station,
on by default; closing waits up to 20 s for it to go) and from Station > Close down (QRT). A QSY goes on
the frequency the net is on, before the rig tunes away: the tune waits
for it to go, up to a minute. Each goes alone in its burst, never from
a ragchew, while paused or receive only. A station heard after its QRT
or QSY is back; until then the station list shows "QRT" or
"QSY 7.110", and the Broadcast tab has a line for each heard.

**Text** (`0x10`): one message, whole, or one part of a long one
(Broadcast, below).

| Field | Bytes | Meaning |
| --- | --- | --- |
| flags | 1 | Bits 0 to 3: the coding (0: text table 0; 15: raw UTF-8; 1 to 14 for later tables). Bit 4: addressed. Bit 5: ack wanted (only when addressed). Bit 6: edited, a fix of a line sent before (Edits, below). Bit 7: 0 |
| to | 2 to 8, when addressed | The station it is for |
| text | the rest | Coded as the flags say |

The sender codes the text both ways and sends the shorter, table 0 on a
tie. A receiver that doesn't have the table named skips the record as
malformed. There is no length inside: the text runs to the end of the
record.

**Ack** (`0x11`): to (the Text's sender, packed), then item (3 bytes,
the Text's sequence number). It answers an addressed Text that asked for
one.

**Ping** (`0x12`), on the group: to (the station asked, packed), number
(2 bytes, the sender's own count, so a Pong names its Ping), mode (a
short string: the Data2G mode the Ping goes in, as `MODES` names it;
empty for the group's). `BCAST HEARD` doesn't say a burst's mode (only
a host with Data2G PR #455 tells it, on the KISS port), so the Ping
carries it.

**Pong** (`0x13`): to (the Ping's sender), number (2, the Ping's), S/N
(1 byte: the S/N the answering host gave for the Ping's burst, in
RepairRequest's S/N code, 0 for none; 128 to 255 read as none). With
five-character calls each is 20 bytes, one or two codewords in most
modes. Pings, below.

**Reaction** (`0x14`): to (the line's sender, packed), item (3 bytes,
the line's sequence number), then reaction (1 byte, an entry in the
palette below; 0 is never sent, and a record with it is malformed). An
Ack and one: with five-character calls, 21 bytes. Reactions, below.

**FileOffer** (`0x20`), in a session: size (4 bytes, at most 307,200),
digest (12 bytes, the whole file's: SHA-256, first 12 bytes), name (a
short string, UTF-8, at most 200 bytes), then kind (1 byte, optional):
`0x00` a plain file, `0x01` a JPEG 2000 picture, `0x02` a Cool-chic
picture (Pictures, below), `0x03` a voice message (Voice, below).
Missing, it is
`0x00`, and a sender leaves it off a plain file; a receiver takes a kind
it doesn't know as `0x00`. The offer is an item; its sequence number
names the transfer from then on.

**FileAnswer** (`0x21`): offer (3), answer (1 byte: 0 accept, 1
decline), and when accepted from (4 bytes): how much of the file the
receiver already holds from an earlier try, so only the rest is sent.
Missing, from is 0.

**FileData** (`0x22`): offset (4 bytes, where in the file these bytes
start), then the bytes, at most 4,096 a record. Its header's seq is the
offer's.

**FileSaved** (`0x23`): offer (3). The receiver has every byte, the
digest matched, and the file is saved under its name.

**FileCancel** (`0x24`): offer (3), reason (1). The top bit of the
reason says who is speaking, which also says whose transfer it ends:

| Reason | Sent by | Means |
| --- | --- | --- |
| `0x01` | sender | The operator stopped it |
| `0x02` | sender | The file could not be read, or the receiver asked to carry on past its end |
| `0x03` | sender | The offer went unanswered |
| `0x81` | receiver | The operator stopped it, or declined after accepting |
| `0x82` | receiver | It could not be written, the bytes came out of order or more than offered, the digest didn't match, it is over 300 KB, or this station may not transmit now |
| `0x83` | receiver | The offer went unanswered |
| `0x84` | receiver | It has enough of a picture (the stop sign): what came is saved |

**FileAnnounce** (`0x30`), in broadcast mode: size (4), piece size (2,
never 0), digest (12, the whole file's), name (short string), then kind
(1 byte, optional, as FileOffer's). An item.

**FilePiece** (`0x31`): index (2), then the piece's bytes. Its header's
seq is the announce's. Piece i holds bytes i × piece size up to the next
piece's start; the last may be short. An index at or past the piece
count names a **parity piece** (Parity, below), as long as the piece
size rounded up to even; Ragtime makes the piece size even, so a parity
piece is no longer than a piece.

**Seal** (`0x40`): the table of contents of what a station has sent
since its last seal. It names each item by a short tag and the whole
list by a root over the items' full hashes, so it stays small and still
binds every byte of every item, which is what a signature over it will
need.

| Field | Bytes | Meaning |
| --- | --- | --- |
| number | 2 | This seal's number: 1 to 65535, then 1 again. Never 0 |
| flags | 1 | Bit 0: round follows. Bit 1: signed (signature at the end). Bit 2: wide (the entries are 12 bytes). Bit 3: apps follow. Bit 4: vouches follow. Bit 5: start, the sender's first seal since it started. Bit 6: again, a copy sent again. Bit 7: a later version's part follows |
| first item | 3 | The first item's sequence number |
| count | 1 | Items listed, at most 255 |
| root | 16 | The first 16 bytes of the root hash (below) |
| entries | 4 each, or 12 when wide | For first item, first item + 1, and so on: the first 4 bytes of its record digest (its **tag**), or all 12 when wide; zeros for an item that never went |
| round | 2, when flagged | A Hand window after the burst (Repairs by Hand): delay in tenths of a second, then channels. Neither 0 |
| apps | when flagged | Sealed App records among the items: how many apps (never 0), then for each, rising by app number: its app number (2), how many places (1, never 0), its places (1 each, rising, counted from 0 at first item, in no other app) and its sub-root (16) |
| vouches | when flagged | Kept for Stage 2: a count (1) of calls of 4 bytes (kind, round 2, tag), then a count (1) of answers of 7 bytes (kind in the top 4 bits and a 28-bit caller, round 2, channel). Version 0 sends none and reads past them |
| later | 1 + n, when flagged | A part a later version adds: its length, then its bytes. Version 0 sends none and reads past it |
| signature | 66, when flagged | Kept for Stage 2: key id (2), then an Ed25519 signature (64). Version 0 sends none and doesn't check one. Nothing follows it |

A seal over one file with a round is 42 bytes with a 5-character call;
over 10 chat lines, 76. A seal decoded with bytes left over, or number
0, is malformed and dropped.

**Tags and the root.** A tag is enough to say "I hold that item" or "I
lack it": 4 bytes tell two different items apart all but once in four
billion. The root makes up the rest. It is the first 16 bytes of

    SHA-256( "ragtime/seal-root/1" 0x00 | hash of each item, in order |
             0xFF | app count (1) | for each app: app (2) | places count (1) | places | sub-root (16) )

where an item's hash is the full 32-byte SHA-256 of its canonical form
(Record digests, below), and 32 zero bytes stand in for an item that
never went and for each sealed App record's place. An app's
**sub-root** is the first 16 bytes of
SHA-256("ragtime/app-root/1" 0x00 | app (2) | the hashes of its records,
in place order). So a station without a plugin checks the root with the
sub-root as given, and a station running it checks the sub-root from
the records it holds.

A listener that holds every item a seal lists, each matching its tag,
works the root out from the hashes it holds. Should the root not match,
one of them matched its tag by chance and isn't the item sealed: it asks
once for the seal **wide** (RepairRequest, below), whose 12-byte entries
say which.

**The seal digest** names a seal in repair requests: the record digest
of the seal with its entries cut to tags, wide and again cleared, and no
signature. So every copy of a seal, wide or not, has the same digest;
the round and the root are in it.

**Copies.** A seal sent again (in a repair round, after a dropped burst,
or when a file's repairs open again) has bit 6 set and opens no Hand
window, though it may still carry its round. Only a first copy whose
time is within 10 minutes of the listener's clock opens one.

**Start.** Seals are numbered one after another, so a listener that
holds seal n and not n − 1 asks for n − 1. A seal with bit 5 is its
sender's first since it started (or took a new callsign): the seals
before it went in an earlier run, or never, and nobody asks for them.

A file is listed once, by its FileAnnounce, whose record covers its
size, piece size and whole-file digest. There is no digest per piece:
Data2G's own coding catches a damaged piece, and the whole-file digest
proves the result. Stage 2 signs seals; version 0's seals are unsigned.

A sealed App record (docs/PLUGINS.md, "Sealed sends") is listed by its
tag like any item, and its app's places and sub-root follow under apps.
A station that doesn't run that app's plugin passes those places over,
as items that never went, and never asks for them.

**RepairRequest** (`0x43`): a listener's word that it lacks something a
seal covers, and how many repair symbols it wants for it.

| Field | Bytes | Meaning |
| --- | --- | --- |
| to | 2 to 8 | Whose seal |
| seal | 2 | Its number; 0 to ask for the seals over the files listed (below) |
| seal digest | 12 | Its seal digest (above); zeros when asking for a seal not heard |
| flags | 1 | Bit 0: send the seal itself again. Bits 1 to 7: the asker's S/N code (below) |
| count | 1 | Items in the seal (0 when it wasn't heard) |
| items | count / 8, rounded up | One bit per item, the first item in the top bit of the first byte: 1 = missing |
| items wanted | 1 | Bits 0 to 6: repair symbols wanted for the items missing, up to 127: as many as are missing, or more for what the asker expects to lose (Parity, below). Bit 7: send the seal again wide, its entries 12 bytes (Tags and the root, above) |
| files | 5 each, to the end | For each file it lacks pieces of: its seq (3), then the parity pieces it wants (2) |

**Seal 0.** Seals count from 1, so a request under seal 0 asks for
whichever seals list the files it names: flag bit 0 set, count 0, and
each file with a want of 0. A listener sends one when it heard a file
(its announce or a piece) but no seal over it, every copy lost.

**The S/N code** in bits 1 to 7 of flags says how well the asker hears
the seal's sender, so the repairs can go in a gear it can copy. It is the
mean of the SNRs the asker's data2g-host reported for that sender's
last 5 bursts in the last 15 minutes, the figure the gearshift's Auto
shifts for. Until 0.2.0 it was the lowest of the 15 minutes, which in
Jeff's AG7EW–KC2G test (2026-10-25) put every repair in the slowest
gear for one deep fade while the path ran up to 10 dB above it; the
parity covers what a fade takes. Senders read either the same way.
Code v = 0
means no figure (a host from before Data2G PR #98, or nothing heard
lately); 1 to 127 mean −24 + (v − 1) × 0.5 dB, so −24 to +39 dB in
half-dB steps, rounded to the nearest and held at both ends.

**RepairRefused** (`0x42`): the seal's sender saying it won't repair
what was asked for, once for every station that asked.

| Field | Bytes | Meaning |
| --- | --- | --- |
| seal | 2 | The seal the refusal is about |
| reason | 1 | 0 stopped sharing (the operator closed its repairs), 1 cancelled (the operator stopped the file and closed its repairs), 2 no longer held (expired, or lost in a restart), 3 closed (out of its sensitivity window, or a file under it had the repair airtime its sender allows) |
| count | 1 | Files the reason covers; 0 means everything under the seal, chat lines too |
| files | 3 each | Each file's seq |

A refusal over one file is 20 bytes with a 5-character call: one
codeword in every Data2G mode. A reason this version doesn't know is a
refusal all the same.

**ItemParity** (`0x44`): a repair symbol over some of the items a seal
lists (Parity, below).

| Field | Bytes | Meaning |
| --- | --- | --- |
| seal | 2 | The seal whose items it covers |
| count | 1 | Items in the seal |
| items | count / 8, rounded up | One bit per item, as in RepairRequest: 1 = covered |
| index | 2 | Which parity symbol: it is named 256 + index |
| bytes | the rest | The symbol, an even number of bytes |

### Fields

**Callsigns** are packed three characters to two bytes, Radix 40: `A`
to `Z` are 1 to 26, `0` to `9` are 27 to 36, `/` is 37, `-` is 38, 0 is
the end mark and 39 is reserved. The call (upper case, 1 to 10
characters, as data2g-host takes it), then an end mark, padded with end
marks to a multiple of three; each three codes c1 c2 c3 become the
16-bit number (c1 × 40 + c2) × 40 + c3. So AG7EW is `077a 22d8`, and a
record's callsign field ends at the first group holding an end mark.

**Locators** pack into 4 bytes: square × 577 + sub + 1, where square is
the four-character square as a number ((field1 × 18 + field2) × 10 +
digit1) × 10 + digit2, and sub is 0 for a four-character locator or 1 +
s1 × 24 + s2 for a six-character one. 0 means none.

**A short string** is a length byte then that many UTF-8 bytes.

**A digest** is the first 12 bytes of a SHA-256.

## Sequence numbers

A station numbers its own records, separately for its broadcasts and for
each session:

- An **item** (Text, FileOffer, FileAnnounce, and an App record sent
  sealed) takes the next number. The first is 1; after `0xFFFFFF` it
  starts again at 1. 0 means no item yet.
- A **part of an item** (FileData, FilePiece) carries its item's number.
- **Anything else** (Hello, Status, Ack, Reaction, the file answers, Seal,
  RepairRequest) carries the newest item's number, so a listener can see
  what it has missed since.

The broadcast numbering is kept across restarts. A session's starts
afresh at 0 with each session, so its first item is 1.

An item is named by (callsign, seq, time). The time tells apart two items
with the same number after the numbers wrap, or after a station loses its
saved numbering.

## Record digests

An item's **record digest** names it in seals and repair requests. It is
the first 12 bytes of its **record hash**, the SHA-256 of the record's
canonical form:

    type (1) | callsign (packed) | seq (3) | time (4) | body

with no length field, and with a Text's body as it is when coded raw
(flags low nibble 15, then the UTF-8 bytes). So the text table a Text
went out in never changes its digest. Any record has one; seals list
only items, by the first 4 bytes of the digest, and the root covers
their full hashes.

## Text coding

Table 0 is Glissando's ham-table Huffman code, exactly: the same codes,
built by `tools/ham_table/gen_table.py` from the same corpus
(`chat_corpus.txt`, `prose.txt`, `phrases.txt`) into
`core/include/ragtime/text/HamTextTable.h`. It codes common chat in about
4.6 bits a character, and 42 common phrases ("CQ CQ", " de ", " 73",
" antenna" and so on) as one symbol each. Any byte not in the table goes
as an escape and the raw byte, so every byte string round-trips, UTF-8
or not.

A whole Text record's text is one coded run, padded with zero bits to the
byte. Zero bits after the last symbol decode to nothing, so the padding
needs no length.

**Table 0 is frozen.** Its codes are a protocol constant: two goldens in
`tests/HamTextTest.cpp` check them, and `gen_table.py --check` checks the
header against the corpus. A better table takes a new number (1 to 14)
and goes beside table 0, never in place of it.

## Sessions

A session (a ragchew) starts only when an operator presses **Call** (the
host sends `CONNECT <me> <them>`) or the host reports one coming in, and
ends only on **Leave** (`DISCONNECT`, which waits for what is still
unacknowledged) or **Leave now** (`ABORT`), the far end leaving, or the
host giving up the link. Nothing else opens or closes one.

1. On `CONNECTED`, each end writes `0xA0` and its Hello on the data port,
   numbered afresh.
2. The first record of the other end's stream must be a Hello. If the
   stream doesn't open with `0xA0` and a Hello, or a record's length or
   type is invalid, it isn't Ragtime's: the reader takes no record from
   it and the screen says so. One whose first byte isn't `0xA0` is
   plain text ("Plain text", above).
3. A known record that doesn't parse is skipped by its length, and counted.
4. The far end's Hello can arrive before `CONNECTED` is read, since they
   come on different ports. Ready the stream reader when a session ends,
   not when one starts.
5. **Reactions** go into the stream as they are chosen (Reactions,
   below), and only once the far end's Hello has takes bit 6.
6. **Leaving.** Before `DISCONNECT`, a station writes a **Status** QRV
   into the session, its farewell, and sends `DISCONNECT` once the host
   has read it (or 10 s on). The far end, finding the farewell in the
   stream, says "Session ended by AG7EW"; a session that ends without one
   is "Link lost" (or, from a host since Data2G PR #122, what its
   `DISCONNECTED` reason says). The farewell and the host's `DISCONNECTED` come on
   different ports, in either order, so a station still reads the stream
   for a second after a session ends without one. Leave now (`ABORT`)
   writes no farewell.
7. **On the group,** each end sends a Status QRL naming its partner when
   a session starts, and a Status QRV when it ends. The host holds the QRL until the session goes idle; a QRL
   still unsent when the session ends is taken back, with no QRV after
   it.

Data2G delivers the session's bytes in order and acknowledges them: the
host's `BUFFER <n>` report is the bytes the host has read from us that the
far end has not yet acknowledged. A station takes its own writes up to
what the host has read minus n as delivered, counting only what it can
be sure of (`session::StreamAccount`):

- A count that rose by k means the host read at least k more bytes,
  since acknowledgements only lower it.
- `BUFFER 0` means everything read is acknowledged. One that comes 2 s
  or more after a write settles that write too: the host reads its data
  port as bytes come and answers each read with a count, so a 0 that late
  is not from before the read. (A read that takes an acknowledgement
  bigger than itself in the same step lowers the count instead of raising
  it; this is what settles it.)

### Files in a session

One file goes to a station at a time; the next waits for it.

1. The sender writes a **FileOffer**. It waits 4 minutes for an answer,
   then cancels (reason `0x03`); the receiver gives it up at the same
   time (`0x83`).
2. The receiver answers with a **FileAnswer**: decline, or accept with
   from. From is the length of a part file the receiver kept from an
   earlier try of the same file (same station, size and digest), else 0.
   An offer over 300 KB is cancelled at once (`0x82`).
3. The sender writes **FileData** records, at most 4,096 bytes each,
   from offset from up to the size, in order.
4. The receiver checks each FileData's offset is where the file has got
   to, and that no more comes than was offered; otherwise it cancels
   (`0x82`) and throws the part away.
5. With every byte in, the receiver checks the whole file's digest
   against the offer's. A match is saved under its name and answered with
   **FileSaved**; a mismatch is thrown away and cancelled (`0x82`). The
   sender counts the file delivered only on FileSaved.
6. Either side can **FileCancel** at any time. A FileSaved that crosses
   the sender's cancel still counts as delivered. The session's stream
   is one queue, so a sender's cancel goes out behind the file bytes the
   host already has (unless the host can cut them, below), and the
   receiver takes those until the cancel comes. A receiver that cancels
   drops what comes after.
7. A transfer cancelled, or a session ending under it, leaves the
   receiver with a part file: every byte that arrived, including those
   of a FileData still coming in (the stream is in order, and the digest
   checks the whole file in the end). It keeps it for 7 days and at most
   8 of them, across restarts, so the same file from the same station
   carries on from it next time. The sender keeps a note of the part it
   sent for as long, so its operator can send the rest.
8. **Leaving** with a transfer under way, a station writes its
   FileCancel (`0x01` or `0x81`) before the farewell, so the far end
   hears why. A file still waiting its turn is offered in the next
   session with that station.

A sender offers nothing until the far end's Hello has come and says it
takes session files. It keeps no more file bytes waiting at the host than
two of the session mode's longest bursts (between 1 and 8 KB), so a Text
typed during a transfer goes out behind at most that much; with a host
that can cut, 8 KB, and a Text cuts in ahead of them. How much is the
sender's own business and not part of the protocol.

The receiver saves under a safe form of the offered name: its last path
part only, without control or direction characters, path separators,
Windows' forbidden characters, leading or trailing dots and spaces, or a
Windows device name, cut to 200 bytes at a character boundary. Auto-accept
never overwrites a file; it numbers the name instead.

### Cuts

Since Data2G PR #118 a host can drop session bytes it holds and hasn't
sent. Ragtime asks for `IONHF ON` when the command port opens (Ion
HF's `DATA2G ON`), and for `DATA2G ON` when that is answered WRONG
(any host but Ion HF); a host that answers WRONG to both is older, and
its sessions go without cuts. With it
on, offsets are host byte offsets: the bytes the data port has taken
this session, counted from `CONNECTED` (Ragtime writes nothing before
it, and the host drops what comes earlier).

A sender cuts when a file of its stops either end with bytes still at
the host, when Leave finds file bytes there, and when a Text is typed
with more than 1 KB waiting there behind file bytes. Nothing changes for
the far end: its stream stays whole, and no record says a cut was made.

1. The sender stops writing, and once nothing has gone to the data port
   for half a second (so the host has read all of it) sends
   `CLEANTXBUFFER n`, n being every byte written.
2. `CLEANTXBUFFER OK drop_from drop_to limbo_from limbo_to`: the host
   dropped `[drop_from, drop_to)`; `[limbo_from, limbo_to)` was on air,
   not yet acknowledged. A drop_to short of n means bytes were still on
   their way to the host; those were kept, so the sender cuts again.
3. With a limbo, it waits for `CLEANTXBUFFER SETTLED from split to`:
   delivered before split, dropped from it.
4. The far end now has the sender's stream up to the first byte cut. The
   host cuts at its own record boundaries, not Ragtime's, so that byte
   may fall inside one of our records: the sender writes the rest of that
   record again, from its copy of what it wrote, then the Texts waiting,
   then every record that began after the cut except FileData, then the
   rest. A file still going carries on from the first FileData cut; one
   that stopped counts as sent only what went before it.
5. `LATE`, `BUFFEREMPTY`, `FAILED`, WRONG, or no answer in 10 s: nothing
   was cut, and writing goes on. A session that ends first (`SETTLED ...
   UNKNOWN`) takes the cut with it. Cuts that leave a hole in the middle
   of the stream (bytes after the cut went on air) can't be mended, and
   the sender leaves at once (Leave now).

## Broadcast

Broadcasts go on the `D2G` group, opened with `BCAST OPEN D2G FROM
<call>`; the host answers with the group's KISS port.

- A **burst** is one or more frames written together as ACKMODE frames,
  each with a 2-byte tag. It is **Sent** when the host has acknowledged
  every tag, and **Not sent** if the host reports `DROPPED`, the command
  port closes, or it waits 2 minutes, counted while no session is up (a
  session holds the group, so a burst waits for it to end).
- Before a burst in another mode, the station sends `BCAST MODE <port>
  <mode>`. Modes are Data2G's, named as the host's `MODES` list names
  them; timings follow that list's airtimes, never Glissando tempos.
- The host reports `BCAST <port> HEARD <call>` for a burst it decoded
  and `LOST` for one it couldn't. The records inside name their senders
  anyway. Since Data2G PR #98 HEARD ends with the burst's SNR (dB,
  average power in 2500 Hz, the gearshift's scale), always the last word;
  a callsign always has a letter, so the two never mix. `BCAST * MISSED
  <submode> <codewords> [snr]` is a burst no port could claim, maybe
  another group's. In a session, `SN` answers `SN <snr>` for the partner's
  last burst, or WRONG before one. A host from before PR #98 sends no
  SNR and answers SN with WRONG, and Ragtime works the same with it,
  less the SNR column and Auto.
- **A message too long for one frame** goes as several Texts, each an
  item of its own in a frame of its own, all in one burst. The sender
  splits between words where it can (at a space, which is dropped) and
  always between UTF-8 characters. A message is at most 2,000 bytes.
- **Check-ins.** A Hello rides along at the front of a message's first
  frame: the first message after the group opens, the first after the
  station's callsign, locator or Accept sessions changes, and then at
  most every 10 minutes. A station may also send a Hello alone, and
  when its host does Hands that check-in calls the roll (below).
- **Addressed Texts.** A Text addressed to a station with ack wanted is
  answered on the group by that station's Ack, at once and without the
  operator; Acks heard together go in one burst. A Text heard again (the
  same callsign, seq and time) is shown once but acknowledged again, since
  the sender is asking because the first Ack went missing.

### Roll calls

A check-in calls the roll (Jeff, 2026-11-12): every Ragtime that hears
it checks in back at once, by Hand. The Hand is Data2G's show of hands
(Data2G PR #146; docs/DATA2G.md, "Hands"): 63 bits, 10.56 s of 6.25 Hz
8-FSK in one of up to 40 channels 60 Hz apart, decoded down to about
-19 dB. Data2G sends a Hand only as an answer, timed from a burst heard,
into the window that burst's sender opened, so a station can't check in
by Hand on its own: it answers someone's roll call.

- **Calling.** Request roll call (Station > Request roll call, Ctrl+I)
  sends a RollCall alone (19 bytes with a five-letter call, one codeword
  in most modes), with a window over all our Hand channels (40,
  or 8 with the 500 Hz setting) `delay` after its burst, armed with
  `HAND LISTEN` before the burst can go. The tag that seeds the Hands'
  CRC is byte 4 of SHA-256 over net control's callsign, a zero byte and
  the round, big-endian, so a Hand can't be credited to another
  station's roll call. A check-in goes as a plain Hello, with no RollCall
  (and a row in the Broadcast tab that says why), until the host has
  shown it does Hands (an OK to `HAND CANCEL` as the link comes up, or
  a REF for any burst; docs/DATA2G.md, "Hands"), while
  a roll call of ours is still under way, and from a ragchew: Data2G
  keeps a session's bursts going through a Hand window, ours and the
  partner's, and they land over the Hands. The host keeps one window at
  a time, so a roll call called while our last window (a seal round's)
  is open waits for that window's `HAND END` before it arms its own and
  goes.
- **Answering.** A station that hears a RollCall answers with `HAND SEND`
  on the burst's reference, `delay` after it, unless it is in a ragchew,
  its operator has turned answering
  off (Settings > Station, on by default), it has answered that round
  already (heard twice), a Hand of its own for another roll call still
  waits to go (the host sends one at a time), or its host gave the frame
  no reference. Nothing else holds it back (Jeff, 2026-11-15): not the
  record's time, and not the `in` list; the host refuses a slot already
  past.
- **The channel** is the first 4 bytes of SHA-256 over the answering
  station's callsign, a zero byte and the round, big-endian, modulo the
  smaller of `channels` and its own channel count. With no channel map,
  each round reshuffles who shares a channel. Two Hands in one channel usually both fail; with 40 channels
  and 10 answering, 8 in 10 have their channel to themselves.
- **Net control** takes each Hand that unpacks (below), drops one whose
  call isn't in the channel that call would pick at 8, 20 or 40 channels
  (a false decode: CRC-16 lets about one through in a hundred 40-channel
  rounds), and lists the rest on the roll call's row, each with the S/N
  its host heard the Hand at, the S/N it heard our roll call at, its
  square and whether it takes sessions. They join the station list and
  the path log as stations heard, and a station's Hand counts as a Hello
  with takes `0x7F` (only a Ragtime that takes all of v0 sends Hands),
  its square kept only where no finer locator is known.
- **Again.** A roll call may follow the last as soon as its window has
  closed, and everyone answers every round (Jeff, 2026-11-15). Until
  then `in` listed the 16-bit hash (the first 2 bytes of SHA-256 over
  the callsign) of each station that had checked in by Hand within 10
  minutes, to keep them quiet; Ragtime now sends it empty and ignores
  one heard. The roll call's row has Request roll call again on its
  menu.

**What a Hand says.** 63 bits, most significant first; Data2G ignores
the top bit of its 16 hex digits:

| Field | Bits | Meaning |
| --- | --- | --- |
| version | 3 | 0 |
| call | 28 | A standard callsign as a number, or `2^28 - 2^22` plus a 22-bit hash of any other |
| square | 15 | The first four characters of the locator, or `0x7FFF` for none |
| S/N | 6 | The roll call as the answering host heard it: 0 for none, else dB + 31, -30 to +32 |
| sessions | 1 | Accepts sessions, as the Hello's flag |
| automatic | 1 | As the Hello's flag |
| 500 Hz | 1 | Sends only 500 Hz modes on this link (the narrow setting) |
| spare | 8 | 0 |

- **A standard callsign** is up to six letters and digits with a digit
  second or third and one to three letters after it, and nothing else
  (W1AW, AG7EW, 2E0ABC; not N0CALL, which has four letters after its
  digit). It is written in six places, a space before a digit that comes
  second and spaces after the letters: a space, digit or letter (37), a
  digit or letter (36), the digit (10), and three letters or spaces
  (27 each), a number below 262,177,560. Each place counts from space,
  then 0 to 9, then A to Z, as they apply, and the number is
  ((((p1 × 36 + p2) × 10 + p3) × 27 + p4) × 27 + p5) × 27 + p6.
- **Any other callsign** (with `/` or `-`, or longer) goes as the top
  22 bits of the first 4 bytes of SHA-256 over the callsign. Net control
  puts it back to a call it has heard (on the group, in the station list
  or the path log); else the row shows the hash, "a call we haven't
  heard (#1a2b3c)".
- **The square** is ((A × 18 + B) × 10 + d1) × 10 + d2 for letters A to
  R counted from 0, below 32,400.
- A Hand of another version, with a call number between the standard
  ones and the hashes, a square past RR99 or spare bits set is not ours,
  or not a Hand: dropped.

The Hand carries the callsign, as Data2G's `docs/hand-burst.md`
recommends, for identification and to catch false Hands. It is still no
signature: it says a station is there, and every claim in it is checked
when traffic moves.

### Pings

A Ping asks one station how well it hears us, and tries a gear both
ways (Jeff, 2026-10-25).

- The pinged station answers with a Pong, by itself, as it answers an
  Ack: in the mode the Ping names when its host offers it, else in the
  group's mode. Its S/N is the figure its host's `BCAST HEARD` gave for
  the Ping's burst; that line and the frame come on different ports in
  either order, so it waits up to 3 s for the figure (one under 2 s old
  counts), then answers without one.
- Every Ping gets its Pong, however soon after the last (Jeff,
  2026-11-03; 0.2 answered at most one every 15 s): an operator pinging
  again most likely lost the last Pong to a fade or too fast a gear.
  The same Ping heard twice (sender, number and time) is answered once, and
  a Ping heard while our Pong to its sender is still waiting for its
  figure or going out isn't answered again: that Pong answers it.
- The pinger reads the S/N it hears the Pong at from its own host, the
  same way. A Pong that doesn't come within twice the mode's listening
  window plus 3 s (at least 20 s) shows as no answer; a late one still
  counts. Nothing is retried by itself, and nothing holds the operator's
  next Ping back while one waits for its Pong.
- A station never pings one whose Hello lacks takes bit 5.
- Pings and Pongs aren't items: they carry the newest item's number, no
  seal lists them, and they are never repaired.

### Reactions

A reaction is a station's emoji or ham word on another station's line
(Jeff's idea, 2026-10-25), named by one byte from a published palette,
never free text, so it stays one codeword or less. Like HamText's table,
the palette is plain language under 97.113 and a protocol constant: a
code keeps its meaning, and new entries go on the end
(`protocol/Reactions.h`; `tests/ProtocolTest.cpp` checks it). A code a
station doesn't know is kept and shown as `?`.

| Code | Shown | Meaning | Code | Shown | Meaning |
| --- | --- | --- | --- | --- | --- |
| 1 | 👍 | thumbs up | 11 | 📻 | radio |
| 2 | ❤️ | heart | 12 | ⚡ | lightning |
| 3 | 😂 | laughing | 13 | 73 | best regards |
| 4 | 😮 | wow | 14 | 88 | love and kisses |
| 5 | 😢 | sad | 15 | RR | roger, received |
| 6 | 🎉 | hooray | 16 | QSL | I confirm |
| 7 | 👏 | applause | 17 | TU | thank you |
| 8 | 🙏 | thanks | 18 | FB | fine business |
| 9 | 👋 | wave | 19 | HI HI | laughing, in CW |
| 10 | ☕ | coffee | 20 | QRZ? | who is calling? |

- **One per station per line.** A later reaction from the same station
  replaces its earlier one. There is no taking one back once it is on
  the air: it has been said.
- **On the group, it rides.** A reaction is cheap in bytes and dear in
  bursts: each burst alone is another key-up, preamble and wait for the
  channel. So a reaction waits up to 30 s to ride in the station's next
  burst (a message, its Acks, a check-in, a ping or a pong), in a frame
  of its own after that burst's frames. If nothing goes in that time it
  goes alone, but lone ones go at most once a minute, every reaction
  waiting in the one burst. One cancelled with what it rode with waits
  again.
- **In a session** it goes into the stream at once, which delivers it
  (Pause sending holds it, as it holds messages).
- **It counts as an Ack.** A reaction to an addressed Text from the
  station it was addressed to says that station has the line, so the
  sender takes it as the Ack.
- A reaction heard before its line (the line comes later, repaired) is
  kept for it, for the last 200 such.
- Reactions aren't items: they carry the newest item's number, no seal
  lists them, they are never repaired, and when signing comes they stay
  unsigned. A station before 0.2.0 skips them as a type it doesn't know.

### Edits

A broadcast line is a draft until its seal goes (Jeff, 2026-11-17:
"allow edit of typos before a seal window closes"). Until then its
sender may fix it: the line's Text goes again under the **same number
and time**, with the new text (and addressee, if that was the typo) and
flag bit 6 set. There is no record of its own and no diff: the whole
line stands alone, so a station that missed the first copy can read the
fix.

- **When.** Still with the sender (not yet the host's), the text is
  swapped before it goes, and nothing is marked, as nobody saw it. With
  the host, it waits until the burst has gone. On the air, it may be
  fixed while no seal lists it. With chat seals off (the default), by
  the same clock: until a seal would have gone, 60 s with nothing new of
  ours on the way, and at most 10 minutes after the line went. A fix
  starts that quiet afresh, as any item of ours does. After that the
  line is final.
- **Airtime.** A fix is a burst of its own: a one-codeword burst, about
  16 s in fsk16r25-r1/3. Ragtime says so before it goes.
- **The seal.** The bit is in the flags byte, so in the record digest:
  the seal lists the line as it was last sent, and a station holding the
  first copy finds it "heard differently" and asks for it (a line it
  heard in the same over, 15 minutes or less before the seal, counts as
  being there for that over). The repair brings the fix. With chat seals
  off nothing repairs a line, and a station that missed the fix keeps
  the first copy.
- **A receiver** that holds the line (sender, number and time) and hears
  it with bit 6 replaces its text, addressee and ack flag, keeps its
  reactions, and shows it edited, with what it first said. A copy
  without bit 6, or the fix it already holds, changes nothing; a later
  fix replaces an earlier one. A line first heard with bit 6 shows
  edited too. An addressed fix asks for an Ack as any line does.
- Each fix is one item, and must fit one frame. A long message split
  into several Texts is fixed a part at a time.
- Ragtime 0.3.1 and earlier hold the first copy: the fix is a duplicate
  to them.

### Seals and repair

`docs/HOW_SEALS_WORK.md` explains the reasoning in plain words with
pictures; this
is what version 0 does. Every timing is in airtimes of Data2G modes, as
the host's `MODES` lists them.

**The sender.**

- It seals its FileAnnounces, and its Texts only when the operator
  asks for it (Ragtime's "Seal my broadcast messages", off by default,
  because a seal costs a transmission of its own). Other records are
  never sealed, except App records a plugin sends sealed (docs/PLUGINS.md,
  "Sealed sends"), which are sealed whatever the chat setting.
- It seals the items it has broadcast and not yet sealed: when nothing
  of its own is on the way and either the last item went 60 s ago or a
  file's first pass has just ended, and in any case once the oldest
  unsealed item is 10 minutes old.
- **A chat seal rides with the next burst.** When the 60 s quiet makes a
  seal due over items with no file among them (chat lines and sealed
  App records), it doesn't key alone at once: it waits for the next
  burst of ours (a line, a reaction, a Hello, a plugin's message) and
  goes at its end, with its round and Hand window where it would
  have one alone, listing only the items before that burst. It goes
  alone once nothing of ours has gone for 3 minutes, or 10 minutes
  after its oldest item. Where the host does Hands and the burst can't
  have the window (a roll call's or a plugin's), or the seal and round
  don't fit, it doesn't ride. Nor does it ride in a burst that sends one
  of its items again or fixes one (Edits), which it would list as it
  was. Each ride saves a keying: on an FSK floor mode the head, a
  control codeword and the key-up, about 5 s, plus a turn of the
  channel.
- **A seal not yet due rides free.** A burst's last codeword is padded
  to its end. A burst of ours whose padding has room for the seal over
  what is settled (not counting lines that can still be fixed, whose
  seal would end the fix) carries it there, so it costs no airtime at
  all. In the FSK modes, where a burst is one frame, the seal goes into
  that frame; elsewhere in a frame of its own when that costs no more.
- A seal lists a run of consecutive numbers. An item that never went (its
  burst was Not sent) is listed with a zero digest, so nobody asks for
  it; a run that starts with such items starts after them. A gap in the
  numbers (unsealed chat between files) ends a run, and the next run is
  another seal. A run too long for one frame goes as several seals, a
  frame each. The seals made at one time are packed into bursts together.
- **A file's seal rides with its last pieces.** The seal over a file
  (and over what else of ours is settled before it) goes in the burst
  that ends the file's first pass, after its pieces, with its round
  where it would have one, when it fits in that burst (12 s at most):
  in a frame of its own, or in the last piece's frame when that is
  cheaper, which in an FSK mode is the only way (a short last piece).
  The pieces come first, so a listener knows what it lacks when the seal
  arrives, and nothing keys again for the seal straight after the file
  (#185: on an empty channel a voice clip ended in a keying for its
  pieces and another, at once, for its seal). A seal riding in a file's
  burst may follow one riding in an earlier file's burst still waiting
  to go, as bursts that yield keep their order. A last burst too full
  for it is followed by the seal alone, as above.
- A seal burst that is Not sent goes again, three tries in all; a seal
  that rode in a file's burst goes again alone, and the pieces go again
  without it.
- When a seal burst is Sent, a **listening window** opens: 3 × the
  airtime of a one-codeword burst in its mode, plus 4 s (52 s in
  fsk16r25-r1/3, 13 s in qpsk-r1/3).
- At the window's end it answers with parity (below), under each seal
  and in each repair gear: as many symbols as the neediest asker in that
  gear wants, not the union of everyone's gaps. For the items, that is
  the items themselves when the wants are at least as many as the items
  asked for, followed by ItemParity for the rest; with fewer wanted,
  that many ItemParity, unless the items themselves take no more
  airtime; and always the items themselves when an ItemParity record
  wouldn't fit a frame. For each file, that many parity pieces, never
  the same one twice. Then come the seals asked under, which open the
  next window when that last burst is Sent. A round is cut at 10
  minutes of airtime, and the rest is asked for again.
- **Sizing per gear.** An asker that lacks M items and wants w symbols
  for them, and lacks m of the items going in one gear, is counted as
  wanting w × m / M of that gear's symbols, rounded up.
- **The repair gear.** Each asker's gear is the fastest on the sender's
  own ladder needing no more than the asker's S/N less 3 dB (the
  gearshift's Auto sum), or gear 1 when even gear 1 needs more. An item
  or piece goes again in the slowest gear of the stations that asked for
  it, and never in a faster gear than it first went in, which failed
  someone already, nor in a slower gear than the sender's floor
  (Ragtime's "Slowest repair gear", none by default) unless it first
  went slower still. A file the operator gave its own repair gear (its
  menu's Repair gear) goes in that gear, whatever the askers say, and
  a station the operator gave its own gear for that file (Repair gear
  for KC2G) has its requests for it answered in that gear, over the
  file's; the other askers keep theirs. A
  request with no S/N, or a sender with no ladder, means the gear it
  first went in. This holds whether the operator chose
  the gear or Auto did. The resend goes gear by gear, fastest first,
  each in sequence order, and the seals go last in the slowest gear
  used, so every asker can copy them; the next window is sized for that
  gear.
- **The slow cap.** Gears slower than the round's own (the newest
  seal's) may take at most 5 minutes of airtime a round (Ragtime's
  "Maximum time spent in repairs per round", 1 to 60 minutes). What doesn't fit is asked for again
  next round, so other stations get a word in between. A round's first
  burst always goes. A file's parity pieces are made to fit the cap, as
  they are numbered one after another: one made and then cut would look
  lost to its listeners (below, Wants). One numbered but never sent all
  the same (cut from a round, taken back as below, or not taken by the
  host) goes first in the next round, lowest first, so the numbers a
  listener hears have no holes (Jeff's bagel_bites.j2k, 2026-11-16:
  holes from repairs taken back on gear changes read as 93% lost, and a
  15-piece file was asked for 72 pieces).
- **The repair airtime cap.** Once a file's repairs have taken the
  airtime its sender allows (Ragtime's "Close a file's repairs after N
  minutes of repair airtime", 30 by default), its seal closes, and a
  request under it is refused (reason 3). The operator may re-open it
  while the seal is still held: the seal goes again, the count starts
  afresh, and a listener that heard the seal after the refusal asks
  again.
- **Closing.** When the operator closes a seal's repairs, or picks a
  file's repair gear, the round's bursts still queued that carry only
  repairs under that seal are taken back; picking one station's gear
  takes back only those carrying nothing but that file's pieces in a
  gear no other asker wanted them in. The one with the host goes
  on; the round's seals still go, so the next requests are answered in
  the new gear, or refused. The parity pieces taken back go first then,
  under the same numbers.
- **Refusals.** A request under a seal the sender won't serve is
  refused at the window's end, in the gear of the weakest station that
  asked, after the seals: a seal closed by the operator (reason 1 if a
  file under it was stopped, else 0), a seal out of its sensitivity
  window (3), pieces of a file it no longer holds (1 or 2, for that
  file), or a seal of its own it no longer keeps (2): one at or up to
  32767 numbers before its newest. Requests for the same seal and reason
  share one refusal, and the same refusal goes at most once in 10
  minutes. A request with no window open opens one for it.
- A window with no requests ends the repairs, except that a seal over a
  file goes again after it, once, in case the seal or a request was lost
  (NORM's flush). A listener that loses both copies still asks, 3
  minutes on (below, "No seal at all" and "A round's seal lost").
- A request that comes with no window open (a listener that pressed
  Receive late) opens one, so others can join it.
- A request under seal 0 is answered with the seal over each file it
  names, at the window's end as any seal asked for. A file not sealed
  yet is left alone, since its seal is coming. One it no longer holds
  is refused (reason 2, under seal 0, naming the file), and one whose
  seal is closed is refused under that seal, naming the file, since the
  asker doesn't hold the seal.
- It answers a seal while the seal is in its **sensitivity window**: one
  of its newest 3 seals, or younger than 4 × the airtime of the items it
  covers, and never past 2 hours, unless the operator keeps it open
  longer or closes it now.

**A listener.**

- It keeps what it heard of each station (items, seals, and which files
  it heard pieces of) for 2 hours.
- On a seal it works out what it lacks: items it never heard or heard
  differently (a sealed App record only when it runs that app's
  plugin), how many pieces it lacks of files it is receiving (less
  the parity pieces it holds), a seal it missed (it holds seal n but
  not n − 1, and seal n isn't a start; the request then has the missed
  seal's number, a zero digest and flag bit 0), and the seal wide when
  it holds every item as listed but the root fails. For each it asks a
  want sized for its loss (Parity, below).
- It asks only about overs it was there for: it holds an item of the
  seal, or a piece of a file the seal lists (the announce may be what it
  lost), or an older seal or item of that station. A station that just
  tuned in doesn't ask for what went before.
- It waits a random time within the window less its own request's
  airtime and 2 s, reckoned in its own mode; with a Hand window heard
  (a seal's round, or a roll call), that wait starts when
  the Hand window is over (Repairs by Hand, below). Requests it hears from
  others to the same station meanwhile speak for it, if their asker's
  gear is no faster than its own (both worked out on its own ladder from
  the two S/N figures; a figure missing counts as the gear in use): the
  seal if they ask for it; its items if one request lacks every item it
  lacks and wants at least as many symbols; a file if one request wants
  at least as many of its parity pieces. If nothing is left, it stays
  quiet. A request from a
  station that hears the sender better would bring the repair back in a
  gear it may not copy, so then it asks too.
- Its request carries its S/N code for the sender.
- A request is one frame. Files past what fits are asked for next round.
- It rebuilds items from ItemParity, and a file's missing pieces from
  parity pieces, as soon as it holds enough (below). An item rebuilt
  must decode as the item the seal lists at its place, with the digest
  the seal gives; a rebuilt file must match its whole-file digest. A
  rebuilt item is then taken as if heard.
- **No seal at all.** A file heard (its announce, or a piece) with no
  seal over it 3 minutes after the last of it came lost every copy of
  its seal. It asks for that seal by the file, under seal 0, and again
  every 3 minutes, at most 10 times, unless another station's request
  asks for it first. With the announce held, only while the operator
  receives the file; without it, the seal brings the announce too.
- **A round's seal lost.** It asks only when it hears a seal, so a lost
  seal at the end of a round would leave it waiting. A listener that
  still lacks something under a seal, with nothing from the sender and
  no request of its own (or speaking for it) for 3 minutes, asks again.
- It keeps each item while a seal over it is kept, so it never seems to
  lack what it holds.
- It stops asking under a seal after 5 requests in a row that brought
  nothing, and asks for a missed seal at most 5 times.
- A refusal heard stops it asking for what the refusal names, for 2
  hours, and a file it covers shows as not repaired, with the reason;
  Ask again is greyed. Hearing a seal again that was refused whole (the
  operator kept it open after all) lifts that refusal.

### Parity

Repairs are **parity**, worked by a Cauchy Reed-Solomon code over
GF(2^16): the 65,536 16-bit numbers, where adding is XOR and
multiplying is done by log tables on the primitive polynomial
x^16 + x^12 + x^3 + x + 1 (`0x1100B`).

- **Symbols.** The data symbols are byte strings of one even length,
  read as 16-bit numbers, most significant byte first. A shorter one
  counts as padded with zeros. Each has a name y: a file's piece by its
  index, an item by its place in the seal (0 for the first item). A
  parity symbol has a name x that is none of the ys: a file's parity
  piece by its index, which is at least the piece count; an ItemParity
  by 256 + index.
- **The sum.** Parity symbol x is, word by word, the sum over every data
  symbol of d_y × 1 / (x + y).
- **Why.** Any k of the data and parity symbols give back all k data
  symbols, whichever k they are (the code is MDS). So one parity symbol
  fills a different gap for each listener that lacks one, and a round
  sized to the neediest listener serves them all. Rebuilding uses the
  inverse of a Cauchy matrix, which has a closed form, so m missing
  symbols take m² work per word.
- **Files.** A file's pieces are the data. A parity piece is as long as
  the piece size rounded up to even. A rebuilt piece is cut back to its
  own length (the last is short).
- **Items.** The items an ItemParity covers are the data, each as its
  encoded record (type, length, header and body, as it went on the
  air), padded to the longest of them rounded up to even. Its bytes are
  that long. ItemParity over the same seal, the same items and the same
  length rebuild together.
- **Wants.** A listener that lacks n symbols and loses about a share p
  of what is sent asks for
  (n + sqrt(n × p / (1 − p))) / (1 − p), rounded up, with p held at 0 to
  0.75: n, plus enough over for the losses, plus about one standard
  deviation of them, so about nine rounds in ten fill every gap. Before
  any repair round, p is the share of the first pass it lost (for a
  file, counted from the first piece it heard, so a late joiner doesn't
  count what went before it; half when it heard none). After one, p is
  the share of the symbols asked for that didn't come, when some came;
  for a file, of the parity pieces sent since it first asked, counted
  by their index from the first after the highest it held then to the
  highest it has heard, so pieces a round cut short never sent don't
  count as lost (in Jeff's test 4 of 21 came of a round cut at 5
  minutes, and the next request asked for 41). Every parity piece
  heard since it asked counts as come, a number under that first one
  too: the sender sends numbers it took back again first.
  A file's want is capped by the sender at four times its pieces.

On paths where some stations lose most of every burst, this matters
most: Ragtime 0.1 sent again the union of every piece anyone lacked,
round after round, and its losers were still missing pieces hours
later. With parity, a file usually reaches every station in a round or
two.

### Repairs by Hand

An early version (Jeff, 2026-11-16; the plan is the doc "Repairs by
Hand"): a station missing something under a seal asks for it with a
Hand, 10.56 s at -19 dB, in place of a RepairRequest burst.

- **The sender** sends a seal with its round (the Seal's flag bit 0:
  delay and channels), and a Hand window over all its channels, 3 s
  after the burst: a burst of its own, or a burst of ours it rides in
  (Seals and repair, above). Only that first copy opens the window: a
  copy sent again has flag bit 6 and opens none, and a listener answers
  only a seal whose time is within 10 minutes of its clock. A seal that
  won't fit one burst with the round, a host with no Hands (no REF
  yet), or a seal sent while we are in a ragchew (whose bursts don't
  stop for Hands), goes without it. The tag is byte 4 of SHA-256 over the sender's
  call, a `0x01` byte and the seal number, big-endian, so a roll call's
  Hand (seed `0x00`) never decodes as a repair Hand, nor the reverse.
- **The listener** that heard the seal, lacks items or pieces of one
  file under it, and isn't in a ragchew or waiting on a Hand of its own
  answers with `HAND SEND` on the burst's reference, in the channel
  given by the first 4 bytes of SHA-256(call, `0x01`, seal) modulo the
  window's channels. That Hand is its request: no RepairRequest goes
  for that lack unless the Hand doesn't go (refused or dropped), when
  it asks by burst as before. A lack wider than one Hand holds (the
  seal itself, the seal wide, an earlier seal, two files, over the caps
  below) asks by burst.
- **Not over the Hands.** A burst keyed in the Hand window would land
  tens of dB over the Hands in its passband, and no host holds for them
  (a host holds its KISS bursts for a burst it hears arriving or a CW
  ID, and a Hand has no header). So any station that hears a seal's
  round, a roll call or a plugin's window keeps every burst of its own,
  chat included, until that window is over (the delay, 10.56 s and the
  0.6 s search after it heard the burst); its request bursts then wait a
  random time within a listening window, as after a seal (ragtime
  #185). Until 2026-12-04 only the request bursts waited, and a line
  typed in the window went over the Hands (Spud's roll calls).
- **The sender** takes each Hand that unpacks and sits in its call's
  channel as a RepairRequest for every item of the seal, with the
  number of symbols wanted, and repairs as for any request. The
  listening window stays open until the Hand window is over (the host's
  `HAND END`), and then a normal listening window more, for the
  requests by burst that waited for the Hands. A round with Hands in it
  goes that much later. Without the first part, in a mode whose window is
  shorter (3 one-codeword bursts and 4 s against 3 s, 10.56 s and the
  0.6 s search), the window would end before the Hands came, the seal
  would go again into the host's hold and key as the Hands ended, and
  the round would wait a window more, while each station that asked by
  Hand, hearing the seal again, asked by burst as well (ragtime #185).

**What a repair Hand says.** 63 bits, most significant first:

| Field | Bits | Meaning |
| --- | --- | --- |
| version | 3 | 1 (a roll call's Hand is 0) |
| call | 28 | As in a roll call's Hand |
| S/N | 6 | As in a roll call's Hand |
| items wanted | 7 | Parity symbols wanted over the seal's items, up to 127 |
| pieces wanted | 9 | Parity symbols wanted over one file's pieces, up to 511 |
| file | 8 | The file's place in the seal (its seq less the seal's first item), `0xFF` for none |
| spare | 2 | 0 |

A Hand that wants nothing, or pieces with no file, is dropped. Not yet
built: holders answering, a shorter window, a confirmed-by list, and
asking by Hand over a seal sent again.

### Broadcast files

- A file is at most 300 KB. Its pieces fill a frame: three codewords in
  the FSK modes, otherwise as much as the 255-byte frame takes, with the
  sender's callsign in each piece's header. A piece's frame is k codewords
  less 3 bytes: COBS's byte, the zero ending the frame, and the zero
  broadcast v3 puts before a frame that starts a codeword
  (`link::framedBytes`, `link::burstDataBytes`). It fills whole codewords
  in v3 and never spills into one more in v2, where it wastes a byte.
- **Bursts stay long.** A burst carries as many pieces as fit 12 s
  and 8 frames (`MAX_BURST_SECONDS`, `MAX_FRAMES_PER_BURST`), whatever
  the path. From Data2G's broadcast v3 (PR
  #121), a lost codeword loses only the frames it touches, so a frame's
  chance doesn't depend on where it sits in the burst, and a longer burst
  pays its control codeword and the 4 s gap below once for more pieces.
  Under v2, a lost codeword lost the rest of its burst, which was why
  shorter bursts on fading paths were considered (ragtime #68), and then
  dropped for v3 (docs/DATA2G.md, "Loss").
- The first pass goes one burst at a time, so others can get a word
  in: the announce, then the pieces, with the announce again ahead of
  every 20 pieces. A burst Not sent goes once more.
- **Room to answer.** A file's burst (and a repair round's, and a
  plugin's App records', "Apps" below) yields: it
  goes no sooner than 4 s after any burst of ours was sent, a chat line
  included, while our own messages may go ahead of it. 4 s is counted
  from the host's Sent, about half a second before its PTT goes off, or
  from PTT OFF when the host reports it, whichever is later, and nothing
  yields while our PTT is on; a station answering at once keys about a
  second in, and its header decodes here about a second after that,
  which holds our next burst. Then each such burst waits 0, 1.5 or 3 s
  more, drawn at random when it is queued: two stations whose bursts
  collided end them together, and with the same wait they handed their
  next to the host on the same clear channel, which sends at once, and
  collided again. 1.5 s is longer than a host takes to hear another
  station key.
  After a message addressed to a station, which asks for its Ack, a
  file's bursts also wait until the Ack is heard or a listening window
  in the message's mode has passed (3 one-codeword bursts and 4 s). An
  Ack goes as soon as the station decodes the message. A reply typed
  while another station's burst was on air waits for it to end, then
  takes each of data2g-host's 1 s slots with probability (P + 1) / 256.
  Ragtime sets KISS P to 191 once the group opens (the host's own default is
  63): 75% a slot, so 94% of such replies go within two slots, inside
  the gap. The operator sees the estimate (pieces, airtime, when repairs end
  at the latest) before it goes; Ragtime refuses a file that would take
  over 2 hours of airtime and warns over 15 minutes.
- **Stopping a share** ends its first pass, not its repairs. What went is
  sealed, and while that seal is fresh (its sensitivity window, above)
  a request on the group for any of its pieces, sent or not, is answered
  on the group with no question to the operator; so a station part way
  through can finish it. Close repairs ends it (Cancelled in the log).
  Stopped before any burst went, it simply ends.
- A listener shows a heard announce, and receives it if the operator
  presses Receive, or without asking if they turned on Receive broadcast
  files automatically (off by default). Pieces heard before their
  announce are held, up to 2 MB, until it comes.
- A listener that stops receiving keeps what came as Incomplete and asks
  for nothing more. One that has given up asking (5 requests that
  brought nothing, above) shows the file as Incomplete too. Ask again
  starts asking afresh under the file's seal, whatever earlier requests
  brought, as long as that seal was heard in the last 2 hours; it can
  also be asked while the file is still being received. With no such
  seal there is nothing to ask under, and the screen says why; the
  pieces kept still count if the sender broadcasts the file again.
  Rejecting a file throws away what came and is logged as Declined.
- A listener asks for parity pieces, not pieces (Parity, above), and
  keeps the parity pieces it hears, those for other stations included,
  until it holds as many pieces and parity pieces as the file has
  pieces; then the missing ones are rebuilt.
- With every piece in, the whole-file digest is checked. A file that
  fails it is fetched once more from the start; a second failure ends
  it. A file announced again with the same size, piece size, digest and
  name takes over the pieces already heard.
- A file still missing pieces once its seal is over 2 hours old, or 2
  hours 10 minutes after anything new came, is shown as incomplete, and
  kept 7 days. Finished files stay on the screen for 24 hours, in memory
  only.
- A file not yet whole (heard, being received or incomplete) is kept on
  disk too, a file each in the app data folder's `broadcast-parts`, so a
  restart loses neither its pieces nor the seals heard over it: the file
  comes back on the Files tab, and a seal still under 2 hours old is
  asked under again (a stopped file still asks for nothing). Heard and
  never received, it goes 24 hours after its announce; incomplete, 7
  days after it went so; saved or rejected, at once. Nothing read back
  is trusted: a piece that doesn't fit the announce is dropped, and a
  file that doesn't parse, or lacks its closing line, is deleted.

### Pictures

A picture is a file with kind `0x01` (JPEG 2000) or `0x02` (Cool-chic),
in a session or on D2G, and goes
by the same rules as any other file: offered or announced, sent, sealed
on D2G and repaired there. What kind adds is how the far end treats it.

- **Only JPEG 2000 goes on the air.** The file is a JPEG 2000
  codestream (ISO/IEC 15444-1, a `.j2k`: SOC, then SIZ), never a JP2
  file and never any other format. Ragtime makes it progressive: the
  9/7 wavelet, quality layers in layer-resolution-component-position
  order, each about twice the bytes of the one before, the first a
  thumbnail's worth. So **any first part of the file decodes to the
  whole picture, softer**, and the rest only sharpens it. A receiver
  decodes nothing else from the air, and nothing over 4,096 pixels
  either way; a file of kind `0x01` that doesn't decode shows only its
  card, as a plain file does.
- **Or Cool-chic** (kind `0x02`, since 2026-10-29): a stream as
  `docs/PICTURE_CODEC.md` sets out, its headers and the network's weights
  first, then its latent grids coarsest first, each flushed on its own.
  Any first part past the weights decodes to the whole picture, softer;
  before them there is nothing to show. A receiver decodes it with the
  same caps (at most 2,048 pixels a side). It tells the two kinds apart
  by the bytes, a JPEG 2000 codestream starting with SOC and SIZ, so a
  sender sets the kind from them too.
- **It shows as it comes.** A receiver may take a picture of up to 64 KB
  without asking, from anyone (Settings, on by default), and shows it
  among the messages, decoding what has come so far. Bigger ones wait
  for Accept or Receive, as other files do.
- **The stop sign.** In a session, the receiver can stop a picture that
  is sharp enough: it saves what came, as the picture it got, and sends
  FileCancel `0x84`. The sender counts the file delivered as far as it
  went, and cuts what the host still holds (Cuts, above). A part file
  is not kept: the receiver saved it.
- **On D2G there is no stop sign:** many stations listen, and one having
  enough says nothing of the rest. The picture is sealed as any file is,
  and a listener that missed pieces asks for parity as for any file.
  The sender keeps the codestream it sent (its sent-pictures folder), so
  it can repair it and send it again byte for byte; the seal's digest is
  of those bytes, never of the picture first picked.
- A receiver from 0.2 or before reads a picture as a plain `.j2k` (or
  `.rcc`) file,
  and the stop sign as the receiver stopping it (`0x84` has the
  receiver's bit set).

### Voice

A voice message is a file with kind `0x03`, in a session or on D2G: a
`.sot` file of speech coded with sotto, Jeff's vocoder
(github.com/baitisj/sotto), at 2,400, 1,200, 600 or 400 bit/s (the
sender's pick, the deck's Rate). Like a picture it goes by
the rules of any file: offered or announced, sent, sealed on D2G and
repaired there. It needs no record type, no Hello bit and nothing from
Data2G. Voice sent as data is data (Jeff, 2026-10-31): it goes wherever
Data2G runs, as pictures do. The format is published here, as 97.309(b)
asks, and nothing in it obscures what is said (97.113(a)(4)).

**The file** is a 7-byte header, then sotto's frames, 6 bytes each, in
time order:

| Field | Bytes | Meaning |
| --- | --- | --- |
| magic | 2 | `So` (`0x53 0x6F`) |
| codec | 1 | `0x02`: sotto v3.8, 2,400 bit/s, what Ragtime sends by default; `0x03`: sotto 1200; `0x04`: sotto 600; `0x05`: sotto 400; `0x01`: sotto v3.6, still played (below) |
| flags | 1 | `0x00`; a reader refuses a file with a flag it doesn't know |
| length | 3 | The clip's length in the codec's frames (20 ms at 2,400, 40 ms at 1,200, 80 ms at 600, 120 ms at 400), every silent frame a run stands for counted |
| frames | the rest | 6 bytes each |

**Codec 1 is sotto v3.6** (Jeff, 2026-10-31), frozen as text table 0
is: its frame, its codebook (shape 9-9-8-8), its energy from the
spectral envelope, its postfilter and its concealment, for 8 kHz speech.

**Codec 2 is sotto v3.8** (Jeff, 2026-11-02), what Ragtime sends since
then: codec 1's frame and codebook, coded from 16 kHz speech, with a
4-8 kHz hiss band. In a frame that is unvoiced in both halves the pitch
field carries no pitch, so v3.8 puts a 6-bit index of that frame's hiss
shape there, and one bit of a speaker-shape side channel (12 bits and a
CRC-4, a bit an unvoiced frame). sotto's 16 kHz decoder adds the band;
its 8 kHz decoder plays codec 2 as codec 1, without it. The other way
round does not work: a codec 1 frame's pitch field read as a hiss index
gives a loud wrong band (about 20 dB too loud on the test clip), which
is why codec 2 has its own number. A library that speaks both says
`sotto v3.8, shape 9-9-8-8` from `sotto_format()`, and Ragtime needs
one: it plays a codec 1 clip through the 8 kHz decoder and doubles the
rate, and a codec 2 clip through the 16 kHz one, five frames behind.

**Codecs 3, 4 and 5 are sotto 1200, 600 and 400 with v3.8's hiss band**
(Jeff, 2026-11-07): v3.7's core codes 0-4 kHz, from 16 kHz speech with
v3.8's voicing rules, and the 4-8 kHz band rides in pitch fields that
carry no pitch (sotto's `sotto_lr_enc16` / `sotto_lr_dec16` and
`sotto_vlr_enc16` / `sotto_vlr_dec16`; `docs/sotto-1200-hiss.md` and
`docs/sotto-vlr.md`, "Hiss band", in sotto). At 1,200 an unvoiced frame
A's pitch field holds a 6-bit hiss index and a side-channel bit, and an
unvoiced frame B's pitch step a 2-bit level and a side bit. At 600 and
400 a superframe with no pitched frame holds the index and side bit in
its pitch centre and a level slope in its pitch slope, and one with one
pitched frame a 2-bit level and a side bit in its slope (its pitch is
then flat). An 8 kHz sotto 1200, 600 or 400 decoder plays them without
the band; as with codecs 1 and 2, a stream coded without the band would
read as a wrong one, so those have no number here. Each keeps the 6-byte frame and makes it a superframe of more
speech, coded together, so a frame no longer decodes alone: sotto
1200's second 20 ms is coded from the halfway point to the next
superframe, and 600's and 400's shapes run on straight lines between
anchors that reach into the next one. Their decoders play a superframe
once they hold the two after it, and rebuild a lone lost one from both
sides. A receiver whose sotto can't decode a rate shows such a clip's
card but can't play it. Ragtime plays them through
sotto's 16 kHz decoders, four superframes behind at 1,200 and 600 and
three at 400 (their own two, and the hiss band layer's 100 ms).

A later sotto that changes the bits is a new codec number, and a
receiver plays only numbers it knows; decoder-only changes can come in
a Ragtime update without one, and so can encoder-only ones. At 2,400
(codecs 1 and 2) each frame is 48 bits for 20 ms, most significant bit
first:

| Field | Bits | Meaning |
| --- | --- | --- |
| voicing | 2 | 0 unvoiced, 1 voiced, 2 mixed, for both 10 ms halves; 3 one half unvoiced and the other mixed, the order following the frame before |
| pitch | 7 | 50 × 10^(code / 127) Hz, 50 to 500 Hz; in codec 2's all-unvoiced frames, the hiss index (6 bits) and a side-channel bit |
| energy | 5 | 0 is silence; else 10 + code × 70 / 31 dB, which is the frame's RMS in dBFS + 87.3 (-75.0 to -7.3 dBFS) |
| shape | 34 | The spectral envelope: four codebook indexes, 9, 9, 8 and 8 bits |

Every frame decodes on its own, so any first part of a clip plays, and a
lost frame costs 20 ms. (Codec 2's hiss band also looks a few frames
either side, and its speaker shape comes over many, but a frame needs
no other to be heard.)

A sotto 1200 superframe (40 ms) is frames A and B: its first 14 bits
are A's voicing, pitch and energy as at 2,400 (energy 0 is silence),
then 18 bits of A's shape, then B's voicing (2), a pitch step (3), an
energy step (3) and a shape residual (8). A sotto 600 (80 ms, four
frames) or 400 (120 ms, six) superframe is a voicing pattern (3 bits,
one of 8 trained patterns; pattern 0 is unvoiced throughout), a pitch
line's centre (7, the same scale as 2,400's pitch) and slope (3), the
mean of the frames' energy codes (5) and a residual from a trained
table (5), then 25 bits of shape anchors.

**Silence runs.** A frame with energy 0 is silence, so its other bits
carry nothing. In a `.sot` file such a frame stands for itself and the
next run count silent frames, the count in the 16 bits after its energy
field (bits 14 to 29, so 1 to 65,536 frames a run frame); its voicing,
pitch and last 18 bits are 0. A two-second pause is then 6 bytes, not
600. A reader expands each run into frames of all zero bits, which
sotto decodes as silence. The frames, runs expanded, add up to the
header's length, or the file is malformed. The slower codecs run the
same way, with their own silent superframe. At 1,200 it is A's energy 0
and B's energy step 0 (code 4: B halfway between this A's energy and
the next one's), the count in the same bits 14 to 29 and every other
bit 0. Any superframe with A's energy 0 and B's step 0 is one, whatever
its hiss fields hold, as sotto's encoder sends in digital silence; the
one before a sound, with B's step below 0, stays as it is. At 600 and
400 it is a mean energy of 0 with the residual that leaves every
frame's energy code at 0 (residual 12 at 600, 17 at 400, the ones
sotto's encoder sends for digital silence), the count in bits 23 to 38
(the anchors' first 16) and every other field 0; any superframe with
that mean and residual is one, whatever else it holds.

**What a sender does before writing.** Silence at both ends goes, and a
quiet pause becomes silence: a run of frames each at least 30 dB under
the clip's loud frames (the 95th percentile of their energy), lasting
200 ms or more, becomes silence but for 40 ms at each end touching
speech (at least a frame, so 80 or 120 ms at 600 and 400), so word
tails and breaths keep their sound. The slower codecs' energy is A's
at 1,200 and the mean at 600 and 400. On sotto's test
clips of read speech this saves about 14% (`tests/VoiceTest.cpp`); a
message with pauses saves more. Only the sender does this, so a reader
needs to know nothing of it.

**A clip may be at most 30 minutes long**, silences included (90,000
frames at 2,400, 45,000 at 1,200, 22,500 at 600, 15,000 at 400); a
reader refuses a header that says more, so a file can't make it fill
memory. A file of kind `0x03` that doesn't read shows only its
card, as a bad picture does.

**Holes.** A frame with a byte missing (a piece lost for good on D2G)
is one lost frame, for sotto's decoder to cover as it covers a lost
frame on 2 m: it holds the last sound 40 ms, fades 6 dB each 20 ms, and
is silent after 80 ms. A lost frame that stood for a silence run makes
the pause shorter, so whatever frames the holes lose against the
header's length go back into them as lost frames, shared by how many
frames each lost: with one hole, everything after it plays in its
place.

**In a session** the stream is reliable and in order, so the far end
can play while the bytes arrive. Arriving at R bytes a second, frame t
(from 0) must be here by the time frame t - 1 plays (sotto's decoder is
one frame behind; at 1,200 and slower, t - 2); the wait before playing is the worst of those over
the file, about S / R - S / P for a clip of S bytes playing at P, and
less where a silence run lets the link catch up. When to start is the
receiver's own business and puts nothing on the air: Ragtime also waits
out one gap between bursts, since a session's bytes come a burst at a
time, and if it runs dry anyway it covers the gap as a lost frame and
carries on from where it stopped. The stop sign (FileCancel `0x84`) works as for pictures: the
receiver keeps what came, and plays it to the end.

**On D2G** a voice message is sealed and repaired as any file. A
receiver plays the first unbroken run of pieces as it comes, and the
whole clip again once repair fills the holes.

A receiver from 0.2 or before reads a voice message as a plain `.sot`
file.

## Apps

Plugins (docs/PLUGINS.md) send their own bytes in App records. Ragtime
never reads those bytes; it routes them by app number to the plugin, on
D2G or in a ragchew, and shows their notices to people.

**App** (`0x50`):

| Field | Bytes | Meaning |
| --- | --- | --- |
| app | 2 | Which plugin (App numbers, below). Never 0 |
| flags | 1 | Bit 0: a to follows. Bit 1: a notice follows. Bit 2: start wanted, a receiver with the plugin but not running starts it for this record. Bit 3: sealed (below). Bit 4: a Hand window follows ("Plugins' Hands", below). Other bits 0, and a receiver ignores any it doesn't know |
| to | 2 to 8, when flagged | The station it is for, packed |
| notice | 1 + n, when flagged | A short string, at most 48 bytes, shown to people: "invites K7ABC to tic-tac-toe" |
| hands | 4, when flagged | The window: round (2, never 0), delay in tenths of a second (1, never 0) and channels (1, never 0). Never with bit 3 |
| data | the rest | The plugin's bytes, any length from 0 |

An App record is not an item: it carries the newest item's number, is
never sealed and never repaired, unless it is sent **sealed** (bit 3,
on D2G only). A sealed one is an item: it takes the next item number,
the next seal lists it (by its tag, with its place and its app's
sub-root under the seal's apps), and a station running its plugin that lacks it asks for it as for
a sealed Text, and gets it again or rebuilt from ItemParity. A station
without the plugin passes it over. A plugin that needs its bytes to
arrive seals them, does its own acknowledgements and retries, or uses a
ragchew, whose stream is reliable. A sealed App record's bit is in its
flags, so in its record digest.

- **On D2G** App records go in Ragtime's bursts through the same queue,
  gear and channel access as chat, packed into frames beside other
  records. A burst of them yields as a file's does ("Room to answer"
  under Broadcast files): no sooner than 4 s after any burst of ours was
  sent, so the station it answered can answer in turn, and a chat line
  typed meanwhile goes ahead of it; one with a Hand window too, its
  window asked for only when it may go, and with no Hello ahead of it. A to is a label, as on an addressed Text: every station
  hears the record. A record never spans two frames, so data, to and
  notice must fit the frame (docs/PLUGINS.md, "The largest message").
- **In a ragchew** they go into the stream to the partner, ahead of file
  data as Texts do. A to, if any, is the partner.
- **A notice** shows as a line in the Broadcast or Session tab on every
  Ragtime that hears it, with the plugin or without: "AG7EW invites K7ABC
  to tic-tac-toe · Tic-tac-toe". A Ragtime without the plugin names it
  from the table below and drops the data.
- **Heard twice:** an App record with the same sender, seq, time and
  body as one already heard is passed to its plugin once.
- **Hello's apps** list the plugins running at the sender, so a ragchew
  partner knows which plugins it can play with.

### Plugins' Hands

A plugin may ask the stations that hear one of its App records to
answer it by Hand (docs/PLUGINS.md, "Hands"): who wants a game of
chess, who votes for which answer. It is a roll call's window opened by
a plugin, with 32 bits of the plugin's own in each Hand in place of the
square and the S/N.

- **The window.** The App record carries bit 4 and its window: a round
  of the sender's own (never 0), the delay after the burst at which the
  Hands go (3 to 20 s, in tenths), and the channels (the first 8, 20 or
  40 of the sender's, no more than it has). It goes in a burst of its
  own on D2G, never in a ragchew, never sealed and never repaired: a
  window rebuilt a minute later is long closed. The sender arms it with
  `HAND LISTEN` before the burst can go, as for a roll call. A station
  has one window at a time (the host keeps one), shared by roll calls,
  seal rounds and plugins: a plugin's waits until the others' are over,
  and while it is open no roll call is called and a seal goes without
  its round. None opens while we are in a ragchew: Data2G keeps a
  session's bursts going through the window.
- **The tag** is byte 4 of SHA-256 over the sender's callsign, the byte
  2, the app number and the round (both big-endian), so a plugin's
  Hands never count in a roll call (byte 0), a seal round (byte 1) or
  another plugin's window.
- **Answering** is the plugin's to choose, with Ragtime's checks: only a
  plugin running that app, allowed Hands by its operator, answers; one
  Hand a window; not in a ragchew, nor while sending is held; only while
  no other Hand of the station's waits to go (the host sends one at a
  time); and only within the delay less a second of hearing the burst.
  The Hand goes on the burst's reference `delay` after it, like a roll
  call's answer.
- **The channel** is the first 4 bytes of SHA-256 over the answering
  station's callsign, the byte 2, the app number and the round,
  big-endian, modulo the smaller of the window's channels and its own.
- **The sender** takes each Hand that unpacks as a plugin's (below),
  drops one whose call isn't in the channel that call would pick at 8,
  20 or 40 channels (a false decode), one from its own call and a second
  from a call heard already, and hands the rest to the plugin with the
  S/N its host heard them at.

**What a plugin's Hand says.** 63 bits, most significant first:

| Field | Bits | Meaning |
| --- | --- | --- |
| version | 3 | 2 |
| call | 28 | The answering station's callsign, as in a roll call's Hand: a standard callsign as a number, or `2^28 - 2^22` plus the 22-bit hash of any other |
| value | 32 | The plugin's own: a game's number, a vote, a bit field of wants |

A Hand of version 2 with a call number between the standard ones and the
hashes is not ours: dropped. Version 1 is a repair round's ("Repairs by
Hand").

### App numbers

Permanent and never reused. A new plugin asks for a number by a pull
request to this table.

| App | Name | Where |
| --- | --- | --- |
| 0 | never sent | |
| 1 | Radio Arcade | https://github.com/tcarwash/radio_arcade |
| 2 | Pixel QSO | https://github.com/tcarwash/pixelqso |
| 3 | Telautograph (the whiteboard) | this repository, `plugins/python/telautograph/` |
| 4 | Tic-tac-toe (the bench's game, PLUGINS.md "The bench's game") | this repository, `tests/TicTacToe.h` |
| 5 | Snow Globus (Christmas lights and snow on Globus; sends nothing) | this repository, `plugins/python/snow_globus/` |
| `0xF000` to `0xFFFE` | for trying things out, never in a released plugin (`0xF000`: the Hello example, `plugins/python/examples/hello/`) | |
| `0xFFFF` | never sent | |

## Growing the protocol

- A receiver skips a record of a type it doesn't know, by its length, and
  keeps it as unknown. New record types need no new version.
- A receiver ignores bytes after the fields it knows in records with a
  fixed layout (Hello, Status, Ack, Ping, Pong, Reaction, FileOffer, FileAnswer,
  FileSaved, FileCancel, FileAnnounce, Seal, RepairRefused), so new
  fields go on the end.
  Text, FileData, FilePiece, RepairRequest, ItemParity and App run to
  the end of the record and can't grow that way.
- A new text table takes a new coding number in Text's flags.
- A change an old receiver would misread takes a new version: `0xA1`,
  and Hello's version 1.

## A worked example

AG7EW's 7th item, the text `CQ CQ de AG7EW`, made at 2026-10-22 00:00
UTC (Unix 1792627200), in a broadcast frame of its own:

    a0                      frame byte: Ragtime, version 0
    10                      type: Text
    14                      length: 20 bytes follow
    07 7a 22 d8             AG7EW: (1×40 + 7)×40 + 34 = 0x077a,
                                   (5×40 + 23)×40 + 0 = 0x22d8
    00 00 07                seq 7
    6a d9 52 00             time 1792627200
    00                      flags: table 0, not addressed
    00 c2 1d 32 45 04 27 c0 the text in table 0 (8 bytes for 14 characters)

23 bytes in all. Its record digest is the SHA-256 of `10 077a22d8 000007
6ad95200 0f` followed by the 14 ASCII bytes, cut to 12 bytes:
`8c8208b632620e86b8884f31`. `tests/ProtocolTest.cpp` checks both.
