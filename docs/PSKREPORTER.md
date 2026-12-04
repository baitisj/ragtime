# Spotting with PSKReporter

[PSKReporter](https://pskreporter.info), Philip Gladstone's map of
who hears whom, takes reception reports from WSJT-X, fldigi, JS8Call and
the rest. Ragtime reports the Data2G stations it hears there too, and
reads back, from the feed at
[mqtt.pskreporter.info](https://mqtt.pskreporter.info), the stations that
report hearing it. Both are off until the operator turns them on in
Settings > Spotting, and each has its own box.

The code is in `core/src/spot/`: `Ipfix` (the datagrams), `Spotter` (the
rules), `Mqtt` (an MQTT 3.1.1 client with no sockets) and `Feed` (the
feed's topics and spots). `app/src/SpotConnection` has the sockets.

## What is reported

Every burst Ragtime decodes from another station, on the D2G broadcast
group or from a ragchew partner, is a spot: the station's callsign, the
frequency, the S/N data2g-host gave, the mode and the station's square
from its Hello, if it sent one. Nothing anyone said goes out, only that
they were heard.

- **The mode** is `DATA2G`. ADIF would file it as MODE `DYNAMIC`,
  SUBMODE `DATA2G` (Andrew Rodland, KC2G), and PSKReporter takes the
  submode. Ragtime is the software (`decoderSoftware`, "Ragtime 0.5.0"),
  as fldigi names itself and not its modes.
- **The frequency** is the middle of the burst on the air. data2g-host
  doesn't know the dial, so it comes from the rig, through rigctld or
  Hamlib (Settings > Rig). Every Data2G mode is centred on 1500 Hz of
  audio, so on USB the burst is at the dial plus 1500 Hz, on LSB the dial
  less 1500 Hz, and on FM at the dial. While the rig's mode isn't being
  read (only the Ear and the gearshift read it), USB is taken below
  30 MHz and nothing is reported above. With no dial, a dial that moved
  in the last 5 seconds, or a frequency outside the amateur bands,
  nothing is reported: a spot on the wrong frequency is worse than none.
- **The S/N** is data2g-host's, the pilot's S/N in 2500 Hz, rounded to a
  whole dB. WSJT-X's figures are in 2500 Hz too, so they compare.
- **Locators.** Ours goes as the operator set it, six characters, or
  four with "Send only the first four characters of my locator" ticked.
  Other stations' squares are always cut to four. A plugin listening
  through a remote receiver may give that receiver's locator instead,
  for one run and never saved, once the operator lets it (PLUGINS.md,
  "Where reports come from"); spots heard before go with the locator
  they were heard at, each place in datagrams of its own.
- **An antenna**, if typed in, goes with ours.
- **KISS without extensions** is not Data2G, so nothing heard on such a
  modem is reported.

### The rules

These are pskdev's (https://pskreporter.info/pskdev), the ones WSJT-X
keeps:

- Spots wait and go together, in one datagram every 5 to 6 minutes. The
  moment is drawn at random each time and counted from when reporting
  began, never on the clock's minute, so Ragtimes don't all send at
  once.
- A station already reported on a band isn't reported there again for an
  hour. Heard twice before the batch goes, it goes once, with its better
  S/N. A station first reported with no square is sent again within the
  hour once its square comes.
- On quitting, what waits goes, unless a batch went in the last minute.
- The datagram's templates go in the first three datagrams and every
  hour after.
- Nothing goes while our callsign or locator is missing (the Spotting
  tab says what it is waiting for).

### The datagram

IPFIX (RFC 7011) by UDP to `report.pskreporter.info`, port 4739, from
one port that stays the same while Ragtime runs (the server keeps our
templates by it). Every field is PSKReporter's own, enterprise 30351,
but `flowStartSeconds` (IPFIX element 150).

| Set | Template | Fields |
| --- | --- | --- |
| Receiver (options template, scope 1) | `0x9992` | `receiverCallsign`, `receiverLocator`, `decoderSoftware`, and `antennaInformation` when there is one |
| Sender | `0x9993` | `senderCallsign`, `frequency` (4 bytes, Hz), `sNR` (1 byte), `mode`, `informationSource` (1 byte, 1: automatic), `senderLocator`, `flowStartSeconds` |

Strings are a length byte and UTF-8, at most 254 bytes. A datagram stays
under 1400 bytes; a batch too big for one goes in two. The header's
sequence counts data records, and its observation domain is a random
number drawn once per run.

## Who hears me

With "Show who hears me" ticked, Ragtime connects to
`mqtt.pskreporter.info`, port 1883, by MQTT 3.1.1 (clean session, a
60-second keep-alive, client id `ragtime-<CALL>-<random>`), and
subscribes at QoS 0 to two topics:

    pskr/filter/v2raw/+/+/<CALL>/#        every spot of us, on any mode
    pskr/filter/v2raw/+/DATA2G/+/<CALL>/#  our own reports, landed

(`/` in a callsign is `.` in a topic.) Each message is a spot in JSON
(`sq f md rp t t_tx sc sl rc rl b`). A Data2G spot of us by another
station goes into the path log as a `heardby` line: that station heard
us, on that band, at that S/N there. Recent work then knows a station
that hears us even if it never sends a burst back, but `heardby` lines
draw nothing in the path strips, give no square and no S/N for the
station's own signal. Our own reports landing only show in the Spotting
tab's status line. Each spot is taken once, by its sequence number.

When the connection drops, Ragtime tries again after 5 seconds, then
twice as long each time up to two minutes, with a little jitter. Names
are looked up on a thread of their own, so a slow DNS never holds the
window. Every connection, batch and problem is a line in the flight
recorder (docs/FLIGHT_RECORDER.md).

The feed is read-only: the reports still go by UDP. It is Tom Fanning's
(M0LTE), who asks that clients subscribe only to what they need and that
apps showing its spots say: "Data from PSK Reporter by Philip Gladstone.
Live spots from mqtt.pskreporter.info by Tom Fanning M0LTE." The
Spotting tab does.

## Privacy

Reporting publishes the operator's callsign, locator (as precise as they
choose), the stations they hear and when, for anyone to see on
pskreporter.info, as every program that spots does. The feed learns the
operator's callsign and address from the subscription. Neither is on
until ticked.

## On the bench

The bench's fake data2g-hosts say so when Ragtime connects (an unasked
`BENCH` line on the command port, which a real data2g-host never sends;
`HostLink::bench()`), and so does `--replay`. Ragtime then sends no
reports to the real PSKReporter hosts, so a test never shows up on the
map.

`ragtime_fake_air --pskr PORT` plays PSKReporter on 127.0.0.1
(`tests/FakePskReporter.*`): on that UDP port it takes the reports and
prints them decoded, and on the same TCP port it plays the feed, passing
each report to whoever follows its receiver, and having a bot station
hear each subscriber 20 seconds after it subscribes and every 90
seconds after. To point a Ragtime at it, set these keys in its
`--config` file, which no window shows:

    [Spotting]
    ReportHost=127.0.0.1
    ReportPort=14739
    FeedHost=127.0.0.1
    FeedPort=14739

with `ragtime_fake_air --pskr 14739`. `Test=1` instead sends to
PSKReporter's test listener (`pskreporter.info`, port 14739) with every
report marked a test; on the bench that is held back too.

`ragtime_spot_test` checks the datagrams byte by byte against pskdev's
examples and the rules by the clock, and `ragtime_fake_pskr_test` sends
a report through the fake and reads it back from its feed.
