# ragtime_core: the socket-free engines (protocol records, Data2G link,
# file transfer, broadcast repair, text coding, Globus projection, the
# gearbox model). No wxWidgets here: everything in core is unit-tested
# under ctest without a display.

configure_file(Version.h.in ${CMAKE_CURRENT_BINARY_DIR}/include/ragtime/Version.h @ONLY)

add_library(ragtime_core STATIC
    src/Version.cpp
    # Words for the operator in their language (the app hands in gettext).
    src/Translate.cpp
    # Package B: protocol v0, the Data2G link, session files, HamText, SHA-256.
    src/files/SessionFiles.cpp
    # Package G: the Files tab's rows and log, session files in a session.
    src/files/FileRows.cpp
    src/files/FileTraffic.cpp
    # Parity repairs: Cauchy Reed-Solomon over GF(2^16).
    src/files/Parity.cpp
    src/files/Sha256.cpp
    src/link/Data2GLink.cpp
    src/link/HostLink.cpp
    src/link/PlainKiss.cpp
    src/link/Reconnect.cpp
    src/protocol/Fields.cpp
    src/protocol/Hands.cpp
    src/protocol/Reactions.cpp
    src/protocol/Records.cpp
    src/protocol/Stream.cpp
    src/text/HamText.cpp
    src/text/PlainText.cpp
    # JSON, for the gearbox thresholds and the plugins' JSON-RPC.
    src/json/Json.cpp
    # Plugins (docs/PLUGINS.md): their JSON-RPC, manifests, menus, and the
    # outbox with its send states and airtime budget.
    src/plugin/Base64.cpp
    src/plugin/Globus.cpp
    src/plugin/Install.cpp
    src/plugin/Link.cpp
    src/plugin/Manifest.cpp
    src/plugin/Menu.cpp
    src/plugin/Outbox.cpp
    src/plugin/Room.cpp
    src/plugin/Rpc.cpp
    src/plugin/Tab.cpp
    src/plugin/Switchboard.cpp
    src/text/Spelling.cpp
    # Package C: Globus, the globe (projection, Natural Earth tables, light).
    src/globus/Globe.cpp
    src/globus/Sun.cpp
    # Package D (gearbox model): src/gearbox/.
    src/gearbox/Gearbox.cpp
    src/gearbox/Submodes.cpp
    # Package E: the station list and the Broadcast tab's engine.
    src/broadcast/BroadcastChat.cpp
    src/broadcast/BroadcastLog.cpp
    src/history/History.cpp
    src/broadcast/Stations.cpp
    src/broadcast/WatchList.cpp
    # Package H: broadcast files, seals and repair.
    src/broadcast/Airtime.cpp
    src/broadcast/BroadcastFiles.cpp
    src/broadcast/BroadcastParts.cpp
    src/broadcast/Seals.cpp
    # Package F (sessions): src/session/.
    src/session/SessionChat.cpp
    src/session/StreamLog.cpp
    src/session/SessionLog.cpp
    # Searching the Broadcast and session logs (the Search tab, Ctrl+F).
    src/search/HistorySearch.cpp
    # One station's engines behind a snapshot and actions (Raggety).
    src/client/Station.cpp
    src/client/StationFiles.cpp
    src/client/StationGear.cpp
    src/client/View.cpp
    src/client/Mdns.cpp
    src/client/Wire.cpp
    # Ham chat read aloud and dictation made back into ham text.
    src/speech/Lexicon.cpp
    # The radio's dial from rigctld (read only), the US data segments, and
    # the path log: src/radio/.
    src/radio/Bands.cpp
    src/radio/DialReader.cpp
    src/radio/HotFrequencies.cpp
    src/radio/Noise.cpp
    src/radio/PathLog.cpp
    src/radio/RecentWork.cpp
    # Rig control: the Rig page's settings, and keying at data2g-host's PTT.
    src/radio/PttFollower.cpp
    src/radio/RigFilter.cpp
    src/radio/RigSettings.cpp
    src/radio/TxMeters.cpp
    src/radio/AutoAlc.cpp
    # Spotting to PSKReporter (IPFIX datagrams) and reading who hears us
    # from its MQTT feed: src/spot/ (docs/PSKREPORTER.md).
    src/spot/Feed.cpp
    src/spot/Ipfix.cpp
    src/spot/Mqtt.cpp
    src/spot/Spotter.cpp
    # The flight recorder: the host link on disk, for reports and --replay.
    src/link/FlightRecorder.cpp
    # The Ear: the spectrum, and finding data2g-host's sound card in
    # PipeWire's graph (the listening itself is in audio/).
    src/ear/AutoSpan.cpp
    src/ear/Edges.cpp
    src/ear/FilterControl.cpp
    src/ear/Graph.cpp
    src/ear/ProcNet.cpp
    src/ear/Spectrum.cpp
    # Voice messages: the microphones and speakers, the radio's card left
    # out (the recording and playing are in audio/).
    src/voice/Devices.cpp
    src/voice/MicCheck.cpp
    # Inline pictures: the detail-preserving downscaler, orientation and
    # what fits the air (the codecs are in image/); the square and subject
    # crops.
    src/picture/Picture.cpp
    src/picture/Crop.cpp
    # Voice messages: the .sot file, the pitch strip and what a clip costs
    # the air (no audio, no codec).
    src/voice/Voice.cpp
    # The microphone deck: its knobs (after Glissando's Dial), meters and
    # push to talk, with no drawing (app/src/VoiceDeck draws them).
    src/deck/Knob.cpp
    src/deck/Meters.cpp
    # Voice: the processing chain from the microphone to sotto (high-pass,
    # leveller, limiter, resampling) and the level figures; the noise
    # reducer is handed in (denoise/).
    src/voice/Chain.cpp
    src/voice/Dsp.cpp
    src/voice/Levels.cpp
    # Which voice message plays and which wait (the cards are in app/).
    src/voice/PlayQueue.cpp
    # A clip's end by the clock, for a speaker that never says.
    src/voice/PlayWatch.cpp
    # Playing a clip while it arrives in a ragchew, and Save as WAV.
    src/voice/ArrivalPlayer.cpp
)

target_include_directories(ragtime_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/include
)
ragtime_warnings(ragtime_core)
