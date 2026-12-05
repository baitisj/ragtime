// The words between ham chat and speech, both ways: a line from the net
// made into words a text-to-speech voice says well, and words a speech
// recogniser heard made back into ham text. Raggety reads the net aloud
// and takes dictation with them (docs/ANDROID.md, "Speech").
//
// Read aloud, a callsign is spelled ("K C 2 G", or "Kilo Charlie Two Golf"
// with phonetics on), "@KC2G" becomes "to K C 2 G", a Q code is spelled
// ("Q T H"), and the common abbreviations become what they stand for
// ("FB" is "fine business", "73" is "seventy-three"). Everything else is
// left for the voice, which says ordinary words and numbers well.
//
// Dictated, a run of spelled letters and digits with at least one of each
// becomes a callsign ("kilo charlie two golf" and "K C two G" are both
// KC2G), "at" before a callsign becomes "@", a spelled Q code is joined
// up ("Q T H" is QTH), and "seventy-three" is 73. The rest is left as the
// recogniser wrote it. Nothing here sends anything: dictation goes into
// the entry line for the operator to look at first.
//
// Pure functions on UTF-8 text; bytes outside ASCII pass through.
#ifndef RAGTIME_SPEECH_LEXICON_H
#define RAGTIME_SPEECH_LEXICON_H

#include <string>

namespace ragtime::speech
{
struct SpeakOptions
{
    // Callsigns in the ITU phonetic alphabet rather than letter by letter.
    bool phonetics = false;
};

// A callsign or locator spelled out: "K C 2 G", or with phonetics
// "Kilo Charlie Two Golf". A stroke is "stroke", a dash "dash".
std::string spell(const std::string& call, bool phonetics);

// A chat line as words a voice says well.
std::string speakable(const std::string& text, const SpeakOptions& options = {});

// What a speech recogniser heard, as ham text for the entry line.
std::string fromDictation(const std::string& words);
} // namespace ragtime::speech
#endif
