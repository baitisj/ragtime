// DialReader: Ragtime's side of a conversation with rigctld (Hamlib's rig
// daemon, localhost:4532 by default), with no sockets. It reads the
// radio's dial frequency every ASK_MS, and while data2g-host transmits
// the rig's transmit meters, and that is all it asks on its own: the radio
// is the source of truth, and the operator's rigctld is often shared with
// other programs (fldigi), so Ragtime sets nothing unasked.
//
// Every line it writes is a question, one at a time. On connecting it asks
// "\chk_vfo", as Hamlib's own rigctl -m 2 does: a rigctld started with
// --vfo answers 1 and wants a VFO named after every command, any other 0
// (a VFO name sent to a rigctld without --vfo would be read as more
// commands). A rigctld too old to know \chk_vfo answers with an RPRT and
// gets no VFO names. Then it asks each meter once, to learn which this rig
// reports, and from then on "f" (get frequency) every ASK_MS. rigctld
// answers "f" with the frequency in Hz on a line of its own, or "RPRT -n"
// for an error.
//
// The meters are levels: "+l ALC", "+l SWR" and "+l RFPOWER_METER_WATTS"
// (or "+l RFPOWER_METER", a share of full power, for a rig that knows no
// watts). The + asks for rigctld's long answer, which names the level
// before its value and ends with an RPRT line, so an answer that comes
// late is never taken for another meter's. With a VFO named they are
// "f currVFO" and "+l currVFO ALC". With them, in turn, "+t" (get_ptt):
// whether the rig itself says it is transmitting, answered "get_ptt:",
// "PTT: 1", RPRT; a rig that keyed when data2g-host said it did says 1
// (Jeff, 2026-12-21, after a day of bursts that never left: data2g-host
// had lost its rigctld). A rigctld with no PTT to read answers RPRT -11
// to the probe and isn't asked again.
//
// Between bursts it also asks "+l STRENGTH", the S-meter in dB over S9,
// every STRENGTH_MS but not in the first SETTLE_MS after a burst (the
// receiver's AGC recovering), for the band's noise (radio::NoiseFloor).
//
// While the Ear is open (setFilterWatch), between bursts it also reads the
// rig's receive filter every FILTER_MS: "+m" (the mode and its passband
// width), then "+l PBT_IN" and "+l PBT_OUT" (radio::RigFilter). Jeff
// agreed to these reads on his shared rigctld (2026-10-26). From a rig
// with a manual notch, also its width where it has one: the extra
// parameter "+p DSP_IF_NOTCH_W" (an FTX-1's; no VFO named, as rigctld
// takes none for a parameter), and "P DSP_IF_NOTCH_W 1" to set it (Jeff,
// 2026-11-28).
//
// It tunes the rig only when the operator picks a frequency (the dial's
// dropdown, Custom..., or Ctrl or Shift with the mouse wheel over it;
// Eduardo N4EAC's idea, Jeff 2026-11-20): "F 7066000" (or "F currVFO
// 7066000"), never while keyed, answered by an RPRT; then the dial is read
// again at once. A newer frequency replaces one not yet sent.
//
// After the meters it asks "G ?" once (or "G currVFO ?"): rigctld answers
// with the rig's VFO operations on one line ("CPY XCHG ... TUNE"), then
// an RPRT. TUNE there means the rig can start its antenna tuner. The
// tuner is started only when the operator presses the connection bar's
// tune button (Jeff, 2026-12-05): "G TUNE" (or "G currVFO TUNE"), never
// while keyed, answered by an RPRT. The rig then keys itself while its
// tuner matches.
//
// The only other thing it sets: the receive filter, when the Ear asks
// (setFilter) with "Let the Ear change the rig's filters" ticked (Jeff,
// 2026-10-26, for his rig held by a shared rigctld). Never while keyed:
// "M USB 2400" when the mode or width differs from the last reading, then
// "L PBT_IN 0.6510" and "L PBT_OUT ..." (with currVFO for a --vfo
// rigctld), one at a time, each answered by an RPRT; then the filter is
// read again at once. A refusal is kept for the Ear to show.
//
// While our transmitter is keyed (the host's PTT report) it asks no dial,
// and the last reading stands; it asks the meters instead, one every
// METER_MS, each as soon as the last is answered or given up. A meter the
// probe was told is unknown (RPRT -1, -4 or -11), or that fails twice in a
// row while keyed, isn't asked again on this connection.
//
// The time is always passed in, so tests run it on a simulated clock.
#ifndef RAGTIME_RADIO_DIAL_READER_H
#define RAGTIME_RADIO_DIAL_READER_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "ragtime/radio/Noise.h"
#include "ragtime/radio/RigFilter.h"
#include "ragtime/radio/RigSettings.h"
#include "ragtime/radio/TxMeters.h"

namespace ragtime
{
namespace radio
{

class DialReader
{
public:
    // The dial is asked this often.
    static constexpr uint64_t ASK_MS = POLL_SECONDS * 1000;
    // An answer not back in this long: asked again.
    static constexpr uint64_t ANSWER_MS = 3000;
    // A reading older than this (keyed time aside) is no longer known. Room
    // for one question given up and the next answered: without the dial,
    // sending stops where only the US data segments are allowed.
    static constexpr uint64_t STALE_MS = ASK_MS + ANSWER_MS + 1000;
    // While keyed, a meter is asked this long after the last answer.
    static constexpr uint64_t METER_MS = 250;
    // Between bursts, the S-meter this often, and not this soon after one.
    static constexpr uint64_t STRENGTH_MS = NoiseFloor::READ_MS;
    static constexpr uint64_t SETTLE_MS = NoiseFloor::SETTLE_MS;
    // While the Ear is open, the filter this often between bursts.
    static constexpr uint64_t FILTER_MS = 2000;

    enum class Meter
    {
        Alc,
        Swr,
        Watts,      // RFPOWER_METER_WATTS
        Power,      // RFPOWER_METER, asked only when the rig knows no watts
        Strength,   // STRENGTH, the S-meter, asked between bursts
        PbtIn,      // PBT_IN and PBT_OUT, asked only while the Ear is open
        PbtOut,
        NotchOn,    // the manual notch (the MN function, "+u"), and
        NotchRaw,   // NOTCHF_RAW, its position: also only while the Ear is open
        NotchHz,    // NOTCHF, its centre in Hz, from a rig with no NOTCHF_RAW
        IfShift,    // IF, IF SHIFT in Hz, from a rig with no PBT (a Yaesu)
        NotchWidth, // the notch's width step, an extra parameter ("+p")
        Ptt,        // the rig's own PTT ("+t"), asked with the meters
    };
    static constexpr int METERS = 13;
    // Probed on connecting: all but the filter's (PROBE_ORDER).
    static constexpr int PROBED = 6;

    // The socket to rigctld has connected or closed.
    void connected(uint64_t nowMs);
    void disconnected();
    bool isConnected() const { return connected_; }

    void bytes(const char* bytes, size_t length, uint64_t nowMs);
    // What to write to rigctld.
    std::string takeOutput();

    // Asks when it is time.
    void tick(uint64_t nowMs);

    // Our transmitter is keyed (the host's PTT report): the meters, not the
    // dial.
    void setKeyed(bool keyed, uint64_t nowMs);
    // The SWR trip is on: while keyed, every other question is the SWR.
    void setSwrWatch(bool on) { swrWatch_ = on; }
    // The Ear is open: read the filter between bursts. Off forgets it.
    void setFilterWatch(bool on, uint64_t nowMs);

    // The rig's filter, once "+m" has been answered while watching.
    const std::optional<RigFilter>& filter() const { return filter_; }
    // rigctld can't say the mode (it answered "+m" with an error).
    bool modeDropped() const { return modeDropped_; }
    // Set the receive filter, between bursts (the Ear, with its box
    // ticked: the caller's check). A newer setting replaces one not yet
    // sent.
    void setFilter(const RigFilter& filter, uint64_t nowMs);
    // Why the last setting was refused ("rigctld refused L PBT_IN 0.6510:
    // RPRT -11"), or empty; settings sent.
    const std::string& filterProblem() const { return filterProblem_; }
    // Closing (Ragtime quitting, the filter put back as found): every
    // filter command not yet sent goes now, without waiting for answers.
    void flushFilter();
    uint64_t filterWrites() const { return filterWrites_; }

    // Tune the rig to hz, between bursts: the operator picked it. A newer
    // frequency replaces one not yet sent.
    void setFrequency(uint64_t hz, uint64_t nowMs);
    // Why the last tune was refused ("rigctld refused F 7066000: RPRT
    // -9"), or empty; tunes sent.
    const std::string& tuneProblem() const { return tuneProblem_; }
    uint64_t tunes() const { return tunes_; }

    // The rig can start its antenna tuner: "G ?" listed TUNE on this
    // connection.
    bool hasTuner() const { return tuner_ == true; }
    // Start the rig's antenna tuner ("G TUNE"), between bursts: the
    // operator pressed the tune button. A press while one waits is the
    // same press.
    void startTuner(uint64_t nowMs);
    // Why the last start was refused ("rigctld refused G TUNE: RPRT -11"),
    // or empty; starts sent.
    const std::string& tunerProblem() const { return tunerProblem_; }
    uint64_t tunerStarts() const { return tunerStarts_; }

    // The dial in Hz; none until rigctld has answered, or once a reading
    // has gone stale.
    std::optional<uint64_t> dialHz(uint64_t nowMs) const;
    // Why there is no reading, for a tooltip: "rigctld answered RPRT -11".
    const std::string& problem() const { return problem_; }
    // rigctld was started with --vfo (it answered \chk_vfo with 1).
    bool vfoMode() const { return vfo_ == Vfo::Yes; }

    // rigctld has answered this meter on this connection.
    bool reads(Meter meter) const { return state_[(int)meter] == State::Answers; }
    bool readsPower() const { return reads(Meter::Watts) || reads(Meter::Power); }
    bool readsAny() const { return reads(Meter::Alc) || reads(Meter::Swr) || readsPower(); }
    bool readsStrength() const { return reads(Meter::Strength); }
    // The meter readings taken while keyed, oldest first, each with one
    // meter in it.
    std::vector<MeterReading> takeReadings();
    // The S-meter readings taken between bursts, in dB over S9.
    std::vector<double> takeStrength();

    // Goes up whenever the reading or its state changes.
    uint64_t version() const { return version_; }

private:
    enum class Vfo
    {
        Asking,     // \chk_vfo not yet answered
        No,
        Yes,
    };
    enum class Ask
    {
        None,
        Vfo,
        Freq,
        Meter,
        Mode,
        Set,        // a filter setting, answered by an RPRT
        Tune,       // "F", answered by an RPRT
        Ops,        // "G ?", answered by the operations and an RPRT
        Tuner,      // "G TUNE", answered by an RPRT
    };
    enum class State
    {
        Unknown,
        Answers,
        Dropped,
    };

    void askNext(uint64_t nowMs);
    // Writes a question, or a setting, and waits for its answer.
    void ask(Ask what, const std::string& line, uint64_t nowMs);
    // "f", or "f currVFO" for a rigctld started with --vfo; then the rest.
    std::string command(const char* name, const std::string& rest = std::string()) const;
    // An answered setting: its problem, or none.
    void settled(std::string& problem, const std::string& asked, const std::string& line, int code);
    void askMeter(int meter, uint64_t nowMs);
    bool askable(int meter) const;
    bool transmitMeter(int meter) const
    {
        return (meter < (int)Meter::Strength || meter == (int)Meter::Ptt) && askable(meter);
    }
    bool askFilter(uint64_t nowMs);
    void queueFilter();
    bool writeFilter(uint64_t nowMs);
    bool filterQuestionsLeft() const;
    static int filterMeter(int step);
    void publishFilter();
    void modeLine(const std::string& line, uint64_t nowMs);
    int pickMeter();
    void answered(uint64_t nowMs);
    void onLine(const std::string& line, uint64_t nowMs);
    void vfoAnswer(const std::string& line);
    void opsLine(const std::string& line, uint64_t nowMs);
    void meterValue(int meter, double value);
    void meterFailed(int meter, int code);

    bool connected_ = false;
    bool keyed_ = false;
    bool swrWatch_ = false;
    Vfo vfo_ = Vfo::Asking;
    Ask asking_ = Ask::None;
    uint64_t askedMs_ = 0;          // the question out
    uint64_t freqDueMs_ = 0;        // the next "f"; 0 at once
    uint64_t meterDueMs_ = 0;
    uint64_t strengthDueMs_ = 0;
    uint64_t unkeyedMs_ = 0;
    uint64_t readMs_ = 0;           // the last answer (or the end of keying)
    std::optional<uint64_t> hz_;
    State state_[METERS] = {};
    int failures_[METERS] = {};
    int probe_ = 0;                 // the next in PROBE_ORDER to probe; PROBED once done
    int askedMeter_ = -1;
    int answering_ = -1;            // the meter whose long answer is coming in
    int turn_ = 0;
    bool swrTurn_ = false;
    std::vector<MeterReading> readings_;
    std::vector<double> strength_;
    bool filterWatch_ = false;
    uint64_t filterDueMs_ = 0;
    int filterStep_ = 0;            // 0 the mode, then filterMeter(step)
    bool inMode_ = false;           // "get_mode:" came: its long answer follows
    int modeWidth_ = 0;
    bool modeDropped_ = false;
    int modeFailures_ = 0;
    std::string modeName_;          // the answer coming in
    std::optional<RigFilter> filter_;
    std::optional<RigFilter> reading_;      // the one coming in
    std::optional<RigFilter> filterWrite_;  // to send
    std::optional<RigFilter> sent_;         // written since the last whole reading
    std::vector<std::string> setLines_;     // its commands still to send
    std::string setLine_;                   // the one out
    std::string filterProblem_;
    uint64_t filterWrites_ = 0;
    std::optional<uint64_t> tuneWrite_;     // the frequency to send
    std::string tuneLine_;                  // the "F" out
    std::string tuneProblem_;
    uint64_t tunes_ = 0;
    bool opsAsked_ = false;                 // "G ?" asked on this connection
    std::optional<bool> tuner_;             // its answer: TUNE listed
    bool tunerWrite_ = false;               // "G TUNE" to send
    std::string tunerLine_;                 // the "G TUNE" out
    std::string tunerProblem_;
    uint64_t tunerStarts_ = 0;
    std::string partial_;
    std::string out_;
    std::string problem_;
    uint64_t version_ = 0;
};

} // namespace radio
} // namespace ragtime

#endif
