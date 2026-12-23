#include "Language.h"
#include "Prefs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <wx/config.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/tokenzr.h>
#include <wx/utils.h>

#include "ragtime/protocol/Fields.h"
#include "ragtime/voice/Devices.h"

using namespace ragtime;

namespace
{

wxConfigBase& config()
{
    return *wxConfigBase::Get();
}

std::string readString(const char* key, const std::string& fallback)
{
    wxString value;
    if (!config().Read(key, &value)) return fallback;
    return std::string(value.utf8_str());
}

std::string configPath;

std::string word(const char* key)
{
    return std::string(config().Read(key, wxString()).utf8_str());
}

// Settings > Rig. A file from before the Rig page has only ReadDial.
ragtime::radio::RigSettings loadRig()
{
    using namespace ragtime::radio;
    RigSettings r;
    if (config().HasEntry("/Radio/Source"))
        r.source = sourceFromWord(word("/Radio/Source"));
    else
        r.source = config().ReadBool("/Radio/ReadDial", false) ? RigSource::Rigctld : RigSource::None;
    r.rigctldHost = readString("/Radio/RigctldHost", r.rigctldHost);
    r.rigctldPort = (int)config().ReadLong("/Radio/RigctldPort", r.rigctldPort);
    r.model = (int)config().ReadLong("/Hamlib/Model", r.model);
    r.port = readString("/Hamlib/Port", r.port);
    r.baud = (int)config().ReadLong("/Hamlib/Baud", r.baud);
    r.dataBits = (int)config().ReadLong("/Hamlib/DataBits", r.dataBits);
    r.stopBits = (int)config().ReadLong("/Hamlib/StopBits", r.stopBits);
    r.parity = parityFromWord(word("/Hamlib/Parity"));
    r.handshake = handshakeFromWord(word("/Hamlib/Handshake"));
    r.dtr = lineFromWord(word("/Hamlib/Dtr"));
    r.rts = lineFromWord(word("/Hamlib/Rts"));
    r.backendConf = readString("/Hamlib/Backend", r.backendConf);
    r.pollSeconds = (int)config().ReadLong("/Hamlib/PollSeconds", r.pollSeconds);
    r.pollSeconds = std::min(std::max(r.pollSeconds, POLL_MIN_SECONDS), POLL_MAX_SECONDS);
    r.keyRig = config().ReadBool("/Hamlib/KeyRig", r.keyRig);
    r.swrTrip = config().ReadBool("/Hamlib/SwrTrip", r.swrTrip);
    r.earFilters = config().ReadBool("/Hamlib/EarFilters", r.earFilters);
    r.ptt = pttFromWord(word("/Hamlib/Ptt"));
    r.pttPort = readString("/Hamlib/PttPort", r.pttPort);
    return r;
}

void saveRig(const ragtime::radio::RigSettings& r)
{
    using namespace ragtime::radio;
    config().Write("/Radio/Source", wxString(sourceWord(r.source)));
    // For a Ragtime from before the Rig page.
    config().Write("/Radio/ReadDial", r.source == RigSource::Rigctld);
    config().Write("/Radio/RigctldHost", wxString::FromUTF8(r.rigctldHost));
    config().Write("/Radio/RigctldPort", (long)r.rigctldPort);
    config().Write("/Hamlib/Model", (long)r.model);
    config().Write("/Hamlib/Port", wxString::FromUTF8(r.port));
    config().Write("/Hamlib/Baud", (long)r.baud);
    config().Write("/Hamlib/DataBits", (long)r.dataBits);
    config().Write("/Hamlib/StopBits", (long)r.stopBits);
    config().Write("/Hamlib/Parity", wxString(parityWord(r.parity)));
    config().Write("/Hamlib/Handshake", wxString(handshakeWord(r.handshake)));
    config().Write("/Hamlib/Dtr", wxString(lineWord(r.dtr)));
    config().Write("/Hamlib/Rts", wxString(lineWord(r.rts)));
    config().Write("/Hamlib/Backend", wxString::FromUTF8(r.backendConf));
    config().Write("/Hamlib/PollSeconds", (long)r.pollSeconds);
    config().Write("/Hamlib/KeyRig", r.keyRig);
    config().Write("/Hamlib/SwrTrip", r.swrTrip);
    config().Write("/Hamlib/EarFilters", r.earFilters);
    config().Write("/Hamlib/Ptt", wxString(pttWord(r.ptt)));
    config().Write("/Hamlib/PttPort", wxString::FromUTF8(r.pttPort));
}

} // namespace

StationPrefs loadStationPrefs()
{
    StationPrefs p;
    p.callsign = readString("/Station/Callsign", p.callsign);
    p.locator = readString("/Station/Locator", p.locator);
    p.gpsdPoll = config().ReadBool("/Station/GpsdPoll", p.gpsdPoll);
    p.gpsdAddress = readString("/Station/GpsdAddress", p.gpsdAddress);
    p.gpsdMinutes = std::clamp((int)config().ReadLong("/Station/GpsdMinutes", p.gpsdMinutes),
                               radio::GPSD_MIN_MINUTES, radio::GPSD_MAX_MINUTES);
    p.host = readString("/Connection/Host", p.host);
    p.kissPort = (int)config().ReadLong("/Connection/KissPort", p.kissPort);
    p.commandPort = (int)config().ReadLong("/Connection/CommandPort", p.commandPort);
    p.plainFrameBytes = (int)config().ReadLong("/Connection/PlainFrameBytes", p.plainFrameBytes);
    p.plainFrameSeconds = config().ReadDouble("/Connection/PlainFrameSeconds", p.plainFrameSeconds);
    p.receivedFolder = receivedFolder();
    p.autoAccept = loadAutoAccept();
    p.sealChat = config().ReadBool("/Broadcast/SealChat", p.sealChat);
    p.answerRollCalls = config().ReadBool("/Broadcast/AnswerRollCalls", p.answerRollCalls);
    p.qrtOnClose = config().ReadBool("/Broadcast/QrtOnClose", p.qrtOnClose);
    p.askQsy = config().ReadBool("/Broadcast/AskQsy", p.askQsy);
    p.notifyBroadcast = config().ReadBool("/Broadcast/Notify", p.notifyBroadcast);
    p.picturesAsTheyCome = config().ReadBool(keys::PICTURES_AS_THEY_COME, p.picturesAsTheyCome);
    p.slowRepairMinutes = (int)config().ReadLong("/Broadcast/SlowRepairMinutes", p.slowRepairMinutes);
    p.slowRepairMinutes = std::min(std::max(p.slowRepairMinutes, SLOW_REPAIR_MIN_MINUTES), SLOW_REPAIR_MAX_MINUTES);
    p.repairFloor = readString("/Broadcast/RepairFloor", p.repairFloor);
    p.repairCap = config().ReadBool("/Broadcast/RepairCap", p.repairCap);
    p.repairCapMinutes = (int)config().ReadLong("/Broadcast/RepairCapMinutes", p.repairCapMinutes);
    p.repairCapMinutes = std::min(std::max(p.repairCapMinutes, REPAIR_CAP_MIN_MINUTES), REPAIR_CAP_MAX_MINUTES);
    p.rig = loadRig();
    p.usSegmentsOnly = config().ReadBool("/Radio/UsSegmentsOnly", p.usSegmentsOnly);
    p.voice.microphone = readString(keys::VOICE_MICROPHONE, "");
    p.voice.speaker = readString(keys::VOICE_SPEAKER, "");
    p.voice.volumeDb = std::min(std::max(config().ReadDouble(keys::VOICE_VOLUME, 0.0), VOICE_VOLUME_MIN_DB),
                                VOICE_VOLUME_MAX_DB);
    p.spotReport = config().ReadBool(keys::SPOT_REPORT, p.spotReport);
    p.spotFeed = config().ReadBool(keys::SPOT_FEED, p.spotFeed);
    p.spotFourCharLocator = config().ReadBool(keys::SPOT_FOUR_CHAR_LOCATOR, p.spotFourCharLocator);
    p.spotAntenna = readString(keys::SPOT_ANTENNA, p.spotAntenna);
    p.seatOn = config().ReadBool("/Seat/On", p.seatOn);
    p.seatPort = std::min(std::max((int)config().ReadLong("/Seat/Port", p.seatPort), 1), 65535);
    p.controlSocketOn = config().ReadBool("/Control/Socket", p.controlSocketOn);
    return p;
}

void saveStationPrefs(const StationPrefs& p)
{
    config().Write("/Station/Callsign", wxString::FromUTF8(p.callsign));
    config().Write("/Station/Locator", wxString::FromUTF8(p.locator));
    config().Write("/Station/GpsdPoll", p.gpsdPoll);
    config().Write("/Station/GpsdAddress", wxString::FromUTF8(p.gpsdAddress));
    config().Write("/Station/GpsdMinutes", (long)p.gpsdMinutes);
    config().Write("/Connection/Host", wxString::FromUTF8(p.host));
    config().Write("/Connection/KissPort", (long)p.kissPort);
    config().Write("/Connection/CommandPort", (long)p.commandPort);
    config().Write("/Connection/PlainFrameBytes", (long)p.plainFrameBytes);
    config().Write("/Connection/PlainFrameSeconds", p.plainFrameSeconds);
    // The default folder stays the default until the operator picks another.
    if (!p.receivedFolder.empty() && p.receivedFolder != receivedFolder()) saveReceivedFolder(p.receivedFolder);
    saveAutoAccept(p.autoAccept);
    config().Write("/Broadcast/SealChat", p.sealChat);
    config().Write("/Broadcast/AnswerRollCalls", p.answerRollCalls);
    config().Write("/Broadcast/QrtOnClose", p.qrtOnClose);
    config().Write("/Broadcast/AskQsy", p.askQsy);
    config().Write("/Broadcast/Notify", p.notifyBroadcast);
    config().Write(keys::PICTURES_AS_THEY_COME, p.picturesAsTheyCome);
    config().Write("/Broadcast/SlowRepairMinutes", (long)p.slowRepairMinutes);
    config().Write("/Broadcast/RepairFloor", wxString::FromUTF8(p.repairFloor));
    config().Write("/Broadcast/RepairCap", p.repairCap);
    config().Write("/Broadcast/RepairCapMinutes", (long)p.repairCapMinutes);
    saveRig(p.rig);
    config().Write("/Radio/UsSegmentsOnly", p.usSegmentsOnly);
    config().Write(keys::VOICE_MICROPHONE, wxString::FromUTF8(p.voice.microphone));
    config().Write(keys::VOICE_SPEAKER, wxString::FromUTF8(p.voice.speaker));
    config().Write(keys::VOICE_VOLUME, p.voice.volumeDb);
    config().Write(keys::SPOT_REPORT, p.spotReport);
    config().Write(keys::SPOT_FEED, p.spotFeed);
    config().Write(keys::SPOT_FOUR_CHAR_LOCATOR, p.spotFourCharLocator);
    config().Write(keys::SPOT_ANTENNA, wxString::FromUTF8(p.spotAntenna));
    config().Write("/Seat/On", p.seatOn);
    config().Write("/Seat/Port", (long)p.seatPort);
    config().Write("/Control/Socket", p.controlSocketOn);
    config().Flush();
}

float voiceGain(double volumeDb)
{
    return (float)std::pow(10.0, volumeDb / 20.0);
}

std::vector<std::string> loadVoiceRadioCards()
{
    return ragtime::voice::splitNames(readString(keys::VOICE_RADIO_CARDS, ""));
}

void saveVoiceRadioCards(const std::vector<std::string>& names)
{
    config().Write(keys::VOICE_RADIO_CARDS, wxString::FromUTF8(ragtime::voice::joinNames(names)));
    config().Flush();
}

bool loadBool(const char* key, bool fallback)
{
    return config().ReadBool(key, fallback);
}

void saveBool(const char* key, bool value)
{
    config().Write(key, value);
}

std::string loadString(const char* key, const std::string& fallback)
{
    return config().Read(key, wxString::FromUTF8(fallback)).ToStdString(wxConvUTF8);
}

void saveString(const char* key, const std::string& value)
{
    config().Write(key, wxString::FromUTF8(value));
}

namespace
{

// A rig or mode as a wxConfig path part: letters, digits, - and _.
std::string pathPart(const std::string& s)
{
    std::string out;
    for (char c : s) out += (std::isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
    return out.empty() ? std::string("_") : out;
}

std::string presetKey(const std::string& rig, const std::string& mode, int n)
{
    return "/Ear/Presets/" + pathPart(rig) + "/" + pathPart(mode) + "/" + std::to_string(n);
}

std::string notchKey(const std::string& rig, const std::string& mode)
{
    return "/Ear/Notch/" + pathPart(rig) + "/" + pathPart(mode);
}

std::string calibrationKey(const std::string& rig, const std::string& mode, int widthHz)
{
    return "/Ear/Calibration/" + pathPart(rig) + "/" + pathPart(mode) + "/" + std::to_string(widthHz);
}

} // namespace

std::optional<ragtime::radio::RigFilter> loadEarPreset(const std::string& rig, const std::string& mode, int n)
{
    // "2400 0.5020 0.4510 1 0.2510 - -": the width, the PBT knobs, the
    // notch on (1) or off (0) and where, as a position (NOTCHF_RAW) or in
    // Hz (NOTCHF), IF SHIFT in Hz, and the notch's width step; a dash for
    // what the rig hasn't. A preset from before the notch has only the
    // first three, one from before the notch in Hz the first five, one
    // from before IF SHIFT the first six, one from before the notch's
    // width the first seven. Read and written in the C locale, whatever the desktop's.
    std::istringstream in(loadString(presetKey(rig, mode, n).c_str(), ""));
    in.imbue(std::locale::classic());
    int width = 0;
    std::string knobs[7];
    if (!(in >> width >> knobs[0] >> knobs[1]) || width <= 0) return std::nullopt;
    in >> knobs[2] >> knobs[3] >> knobs[4] >> knobs[5] >> knobs[6];
    ragtime::radio::RigFilter f;
    f.mode = mode;
    f.widthHz = width;
    std::optional<double> notch;
    std::optional<double>* fields[3] = {&f.pbtIn, &f.pbtOut, &notch};
    for (int i = 0; i < 7; i++)
    {
        if (knobs[i].empty() || knobs[i] == "-") continue;
        std::istringstream k(knobs[i]);
        k.imbue(std::locale::classic());
        double v = 0;
        if (!(k >> v)) continue;
        if (i == 6)
            f.notchWidth = std::max(0, (int)std::lround(v));
        else if (i == 5)
            f.ifShiftHz = (int)std::lround(v);
        else if (i == 4)
            f.notchHz = (int)std::lround(v);
        else if (i == 3)
            f.notchRaw = v;
        else
            *fields[i] = v;
    }
    if (notch) f.notchOn = *notch != 0;
    return f;
}

void saveEarPreset(const std::string& rig, int n, const ragtime::radio::RigFilter& f)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.setf(std::ios::fixed);
    out.precision(4);
    out << f.widthHz;
    const std::optional<double> notch = f.notchOn ? std::optional<double>(*f.notchOn ? 1 : 0) : std::nullopt;
    for (const std::optional<double>& v : {f.pbtIn, f.pbtOut, notch, f.notchRaw})
    {
        out << ' ';
        if (v)
            out << *v;
        else
            out << '-';
    }
    for (const std::optional<int>& v : {f.notchHz, f.ifShiftHz, f.notchWidth})
    {
        out << ' ';
        if (v)
            out << *v;
        else
            out << '-';
    }
    saveString(presetKey(rig, f.mode, n).c_str(), out.str());
    config().Flush();
}

std::optional<ragtime::ear::KnobModel> loadEarCalibration(const std::string& rig, const std::string& mode,
                                                          int widthHz)
{
    // An older single number (Hz per knob alone) reads as none: calibrate again.
    return ragtime::ear::KnobModel::fromText(loadString(calibrationKey(rig, mode, widthHz).c_str(), ""));
}

void saveEarCalibration(const std::string& rig, const std::string& mode, int widthHz,
                        const ragtime::ear::KnobModel& model)
{
    saveString(calibrationKey(rig, mode, widthHz).c_str(), model.text());
    // Half a minute of the operator's band: kept at once.
    config().Flush();
}

ragtime::ear::NotchModel loadEarNotch(const std::string& rig, const std::string& mode)
{
    return ragtime::ear::NotchModel::fromText(loadString(notchKey(rig, mode).c_str(), ""))
        .value_or(ragtime::ear::NotchModel());
}

void saveEarNotch(const std::string& rig, const std::string& mode, const ragtime::ear::NotchModel& model)
{
    saveString(notchKey(rig, mode).c_str(), model.text());
}

int loadInt(const char* key, int fallback)
{
    return (int)config().ReadLong(key, fallback);
}

void saveInt(const char* key, int value)
{
    config().Write(key, (long)value);
}

uint32_t loadNewestItem(const std::string& callsign)
{
    if (callsign.empty()) return 0;
    long value = config().ReadLong(wxString::FromUTF8("/Broadcast/Numbering/" + callsign), 0);
    return value > 0 && value <= 0xFFFFFF ? (uint32_t)value : 0;
}

void saveNewestItem(const std::string& callsign, uint32_t newest)
{
    if (callsign.empty()) return;
    config().Write(wxString::FromUTF8("/Broadcast/Numbering/" + callsign), (long)newest);
    config().Flush();
}

std::vector<broadcast::Column> loadColumns()
{
    wxString saved;
    if (!config().Read("/Stations/Columns", &saved)) return broadcast::defaultColumns();
    std::vector<broadcast::Column> out;
    wxStringTokenizer words(saved, ",");
    while (words.HasMoreTokens())
    {
        broadcast::Column c;
        if (broadcast::columnFromKey(std::string(words.GetNextToken().utf8_str()), c)) out.push_back(c);
    }
    // A column this Ragtime has that the saved list's never knew of shows,
    // in its place: the operator never turned it off. A list saved before
    // "/Stations/ColumnsKnown" knew the first nine (Band and Frequency
    // came in with issue #234).
    std::vector<std::string> known;
    wxString knownSaved;
    if (config().Read("/Stations/ColumnsKnown", &knownSaved))
    {
        wxStringTokenizer keys(knownSaved, ",");
        while (keys.HasMoreTokens()) known.push_back(std::string(keys.GetNextToken().utf8_str()));
    }
    else
        known = {"call", "status", "heard", "locator", "distance", "bearing", "key", "services", "snr"};
    for (size_t i = 0; i < broadcast::ALL_COLUMNS.size(); i++)
    {
        broadcast::Column c = broadcast::ALL_COLUMNS[i];
        if (std::find(known.begin(), known.end(), broadcast::columnKey(c)) != known.end()) continue;
        if (std::find(out.begin(), out.end(), c) != out.end()) continue;
        // After the nearest shown column before it in the table's order.
        auto at = out.begin();
        for (size_t j = i; j-- > 0;)
        {
            auto shown = std::find(out.begin(), out.end(), broadcast::ALL_COLUMNS[j]);
            if (shown != out.end())
            {
                at = shown + 1;
                break;
            }
        }
        out.insert(at, c);
    }
    // The call is always there: it names the row.
    bool hasCall = false;
    for (broadcast::Column c : out) hasCall = hasCall || c == broadcast::Column::Call;
    if (!hasCall) out.insert(out.begin(), broadcast::Column::Call);
    return out;
}

void saveColumns(const std::vector<broadcast::Column>& columns)
{
    wxString saved;
    for (broadcast::Column c : columns)
    {
        if (!saved.empty()) saved += ",";
        saved += broadcast::columnKey(c);
    }
    config().Write("/Stations/Columns", saved);
    wxString known;
    for (broadcast::Column c : broadcast::ALL_COLUMNS)
    {
        if (!known.empty()) known += ",";
        known += broadcast::columnKey(c);
    }
    config().Write("/Stations/ColumnsKnown", known);
}

void loadGearshift(gearbox::Gearshift& shift)
{
    int width = (int)config().ReadLong("/Gearshift/Width", (long)gearbox::Width::Hz2400);
    int path = (int)config().ReadLong("/Gearshift/Path", (long)gearbox::Path::Calm);
    if (width >= 0 && width < (int)gearbox::ALL_WIDTHS.size()) shift.setWidth(gearbox::ALL_WIDTHS[width]);
    if (path >= 0 && path < gearbox::PATH_COUNT) shift.setPath(gearbox::ALL_PATHS[path]);
    // Before the 500 Hz switch had its own key it followed the width.
    shift.setNarrowOnly(config().ReadBool(keys::NARROW_ONLY, shift.width() == gearbox::Width::Hz500));
    // By mode, not number: the gears come once the host lists its modes.
    wxString mode = config().Read("/Gearshift/Mode", "");
    if (!mode.empty()) shift.selectMode(std::string(mode.utf8_str()));
    shift.setAuto(config().ReadBool("/Gearshift/Auto", false));
}

void saveGearshift(const gearbox::Gearshift& shift)
{
    config().Write("/Gearshift/Width", (long)shift.width());
    config().Write("/Gearshift/Path", (long)shift.path());
    config().Write("/Gearshift/Auto", shift.isAuto());
    std::optional<gearbox::Gear> chosen = shift.chosen();
    std::string mode = shift.chosenMode();
    if (mode.empty() && chosen) mode = chosen->mode;
    config().Write("/Gearshift/Mode", wxString::FromUTF8(mode));
    config().Flush();
}

std::string receivedFolder()
{
    std::string folder = readString(keys::RECEIVED_FOLDER, "");
    if (!folder.empty()) return folder;
    wxFileName dir = wxFileName::DirName(wxStandardPaths::Get().GetDocumentsDir());
    dir.AppendDir(_("Ragtime received"));
    return std::string(dir.GetPath().utf8_str());
}

void saveReceivedFolder(const std::string& folder)
{
    config().Write(keys::RECEIVED_FOLDER, wxString::FromUTF8(folder));
}

namespace
{

std::vector<std::string> readCalls(const char* key)
{
    std::vector<std::string> calls;
    wxStringTokenizer words(wxString::FromUTF8(readString(key, "")), ", ");
    while (words.HasMoreTokens())
    {
        std::string call = protocol::normalCallsign(std::string(words.GetNextToken().utf8_str()));
        if (!call.empty()) calls.push_back(call);
    }
    return calls;
}

void writeCalls(const char* key, const std::vector<std::string>& calls)
{
    wxString saved;
    for (const std::string& call : calls)
    {
        if (!saved.empty()) saved += ",";
        saved += wxString::FromUTF8(call);
    }
    config().Write(key, saved);
}

} // namespace

std::vector<std::string> loadAutoAccept()
{
    return readCalls(keys::AUTO_ACCEPT);
}

void saveAutoAccept(const std::vector<std::string>& calls)
{
    writeCalls(keys::AUTO_ACCEPT, calls);
}

std::vector<std::string> loadWatchList()
{
    return readCalls(keys::WATCH_LIST);
}

void saveWatchList(const std::vector<std::string>& calls)
{
    writeCalls(keys::WATCH_LIST, calls);
    config().Flush();
}

void setConfigPath(const std::string& path)
{
    configPath = path;
}

std::string appDataDir()
{
#if defined(__UNIX__) && !defined(__WXMAC__)
    // wx's user data folder here is ~/.Ragtime, the very path wxFileConfig
    // keeps the settings file at, so a folder can't be made there. Data
    // goes where XDG says instead: $XDG_DATA_HOME/ragtime, by default
    // ~/.local/share/ragtime.
    wxString base;
    if (!wxGetEnv("XDG_DATA_HOME", &base) || !wxIsAbsolutePath(base))
    {
        wxFileName share = wxFileName::DirName(wxGetHomeDir());
        share.AppendDir(".local");
        share.AppendDir("share");
        base = share.GetPath();
    }
    wxFileName dir = wxFileName::DirName(base);
    dir.AppendDir("ragtime");
    return std::string(dir.GetPath().utf8_str());
#else
    // %APPDATA%\Ragtime, ~/Library/Application Support/Ragtime: the
    // settings live elsewhere (the registry, ~/Library/Preferences).
    return std::string(wxStandardPaths::Get().GetUserDataDir().utf8_str());
#endif
}

std::string filesLogPath()
{
    if (!configPath.empty()) return configPath + ".files";
    wxFileName file(wxString::FromUTF8(appDataDir()), "files.log");
    return std::string(file.GetFullPath().utf8_str());
}

std::string sessionLogDir()
{
    if (!configPath.empty()) return configPath + ".sessions";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("sessions");
    return std::string(dir.GetPath().utf8_str());
}

std::string broadcastLogPath()
{
    if (!configPath.empty()) return configPath + ".broadcast.log";
    wxFileName file(wxString::FromUTF8(appDataDir()), "broadcast.log");
    return std::string(file.GetFullPath().utf8_str());
}

std::string broadcastPartsDir()
{
    if (!configPath.empty()) return configPath + ".broadcast-parts";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("broadcast-parts");
    return std::string(dir.GetPath().utf8_str());
}

std::string pathLogPath()
{
    if (!configPath.empty()) return configPath + ".paths.log";
    wxFileName file(wxString::FromUTF8(appDataDir()), "paths.log");
    return std::string(file.GetFullPath().utf8_str());
}

std::string sentPicturesDir()
{
    if (!configPath.empty()) return configPath + ".sent-pictures";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("sent-pictures");
    return std::string(dir.GetPath().utf8_str());
}

std::string sendsDir()
{
    if (!configPath.empty()) return configPath + ".sends";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("sends");
    return std::string(dir.GetPath().utf8_str());
}

std::string seatUploadsDir()
{
    if (!configPath.empty()) return configPath + ".seat-uploads";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("seat-uploads");
    return std::string(dir.GetPath().utf8_str());
}

// "Token" in the key keeps it out of reports (link::reportableSetting).
std::string loadSeatPhones() { return readString("/Seat/PhoneTokens", ""); }

void saveSeatPhones(const std::string& text)
{
    config().Write("/Seat/PhoneTokens", wxString::FromUTF8(text));
    config().Flush();
}

std::string sentVoiceDir()
{
    if (!configPath.empty()) return configPath + ".sent-voice";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("sent-voice");
    return std::string(dir.GetPath().utf8_str());
}

std::string hotFrequenciesPath()
{
    if (!configPath.empty()) return configPath + ".frequencies.txt";
    wxFileName file(wxString::FromUTF8(appDataDir()), "frequencies.txt");
    return std::string(file.GetFullPath().utf8_str());
}

std::string pluginsDir()
{
    if (!configPath.empty()) return configPath + ".plugins";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("plugins");
    return std::string(dir.GetPath().utf8_str());
}

std::string pluginDataDir()
{
    if (!configPath.empty()) return configPath + ".plugin-data";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("plugin-data");
    return std::string(dir.GetPath().utf8_str());
}

namespace
{
std::vector<std::string> devPluginFolders;

std::string pluginKey(const std::string& id, const char* what)
{
    return "/Plugins/" + id + "/" + what;
}
} // namespace

void addDevPlugin(const std::string& folder)
{
    devPluginFolders.push_back(folder);
}

const std::vector<std::string>& devPlugins()
{
    return devPluginFolders;
}

bool pluginOn(const std::string& id)
{
    return loadBool(pluginKey(id, "On").c_str(), false);
}

void setPluginOn(const std::string& id, bool on)
{
    saveBool(pluginKey(id, "On").c_str(), on);
}

bool pluginSends(const std::string& id)
{
    return loadBool(pluginKey(id, "Sends").c_str(), true);
}

void setPluginSends(const std::string& id, bool sends)
{
    saveBool(pluginKey(id, "Sends").c_str(), sends);
}

bool pluginSeals(const std::string& id)
{
    return loadBool(pluginKey(id, "Seals").c_str(), true);
}

void setPluginSeals(const std::string& id, bool seals)
{
    saveBool(pluginKey(id, "Seals").c_str(), seals);
}

bool pluginHands(const std::string& id)
{
    return loadBool(pluginKey(id, "Hands").c_str(), true);
}

void setPluginHands(const std::string& id, bool hands)
{
    saveBool(pluginKey(id, "Hands").c_str(), hands);
}

bool pluginUnrestricted(const std::string& id)
{
    return loadBool(pluginKey(id, "Unrestricted").c_str(), false);
}

void setPluginUnrestricted(const std::string& id, bool unrestricted)
{
    saveBool(pluginKey(id, "Unrestricted").c_str(), unrestricted);
}

bool pluginLocator(const std::string& id)
{
    return loadBool(pluginKey(id, "Locator").c_str(), false);
}

void setPluginLocator(const std::string& id, bool locator)
{
    saveBool(pluginKey(id, "Locator").c_str(), locator);
}

bool pluginDeskRead(const std::string& id)
{
    return loadBool(pluginKey(id, "DeskRead").c_str(), false);
}

void setPluginDeskRead(const std::string& id, bool deskRead)
{
    saveBool(pluginKey(id, "DeskRead").c_str(), deskRead);
}

std::map<std::string, bool> pluginLayerChoices(const std::string& id)
{
    // Layer ids have no spaces: one line of "+id" (ticked) and "-id"
    // (unticked), a space between.
    std::istringstream in(loadString(pluginKey(id, "Layers").c_str(), ""));
    std::map<std::string, bool> choices;
    std::string word;
    while (in >> word)
    {
        if (word.size() > 1 && (word[0] == '+' || word[0] == '-')) choices[word.substr(1)] = word[0] == '+';
    }
    return choices;
}

void setPluginLayerChoices(const std::string& id, const std::map<std::string, bool>& choices)
{
    std::string line;
    for (const auto& c : choices) line += (line.empty() ? "" : " ") + std::string(c.second ? "+" : "-") + c.first;
    saveString(pluginKey(id, "Layers").c_str(), line);
}

std::string spellingWordsPath()
{
    if (!configPath.empty()) return configPath + ".words.txt";
    wxFileName file(wxString::FromUTF8(appDataDir()), "words.txt");
    return std::string(file.GetFullPath().utf8_str());
}

std::string flightRecorderDir()
{
    if (!configPath.empty()) return configPath + ".flight";
    wxFileName dir = wxFileName::DirName(wxString::FromUTF8(appDataDir()));
    dir.AppendDir("flight");
    return std::string(dir.GetPath().utf8_str());
}

broadcast::Seals::Chain loadSealChain(const std::string& callsign)
{
    broadcast::Seals::Chain chain;
    if (callsign.empty()) return chain;
    wxString saved;
    if (!config().Read(wxString::FromUTF8("/Broadcast/Seals/" + callsign), &saved)) return chain;
    // "<number> <digest in hex>"
    std::string text(saved.utf8_str());
    size_t space = text.find(' ');
    if (space == std::string::npos || text.size() - space - 1 != 2 * protocol::DIGEST_BYTES) return chain;
    long number = std::strtol(text.substr(0, space).c_str(), nullptr, 10);
    if (number <= 0 || number > 0xFFFF) return chain;
    for (size_t i = 0; i < protocol::DIGEST_BYTES; i++)
    {
        std::string pair = text.substr(space + 1 + 2 * i, 2);
        chain.digest[i] = (uint8_t)std::strtoul(pair.c_str(), nullptr, 16);
    }
    chain.number = (uint16_t)number;
    return chain;
}

void saveSealChain(const std::string& callsign, const broadcast::Seals::Chain& chain)
{
    if (callsign.empty() || chain.number == 0) return;
    std::string text = std::to_string(chain.number) + " " + protocol::hex(chain.digest);
    config().Write(wxString::FromUTF8("/Broadcast/Seals/" + callsign), wxString::FromUTF8(text));
    config().Flush();
}
