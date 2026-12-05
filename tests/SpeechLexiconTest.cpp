// Ham chat read aloud and dictation made back into ham text
// (speech::Lexicon), both ways.
#include <string>

#include "Check.h"
#include "ragtime/speech/Lexicon.h"

using namespace ragtime;

int main()
{
    // Spelling: letters and digits, or the ITU alphabet.
    CHECK_EQ(speech::spell("KC2G", false), std::string("K C 2 G"));
    CHECK_EQ(speech::spell("kc2g", true), std::string("Kilo Charlie Two Golf"));
    CHECK_EQ(speech::spell("W1AW/P", false), std::string("W 1 A W stroke P"));

    // Read aloud: callsigns, @, Q codes and abbreviations.
    CHECK_EQ(speech::speakable("QSL, see you on 40m"), std::string("Q S L, see you on 40m"));
    CHECK_EQ(speech::speakable("@KC2G tnx fer the call, 73!"),
             std::string("to K C 2 G thanks for the call, seventy-three!"));
    CHECK_EQ(speech::speakable("ur sig FB here in CN87"), std::string("your sig fine business here in C N 8 7"));
    CHECK_EQ(speech::speakable("QRZ? de k7qth"), std::string("Q R Z? from K 7 Q T H"));
    CHECK_EQ(speech::speakable("(W1AW) heard", {true}), std::string("(Whiskey One Alfa Whiskey) heard"));
    // Numbers with units, ordinals and frequencies are the voice's to say.
    CHECK_EQ(speech::speakable("100w into a dipole, 2nd try on 14.105"),
             std::string("100w into a dipole, 2nd try on 14.105"));
    // Words a voice says well are left alone, UTF-8 included.
    CHECK_EQ(speech::speakable("Grüße aus Köln 🙂"), std::string("Grüße aus Köln 🙂"));
    CHECK_EQ(speech::speakable("  two   spaces  "), std::string("two spaces"));

    // Dictation: spelled callsigns, phonetic or letter by letter.
    CHECK_EQ(speech::fromDictation("my call is kilo charlie two golf"), std::string("my call is KC2G"));
    CHECK_EQ(speech::fromDictation("K C two G"), std::string("KC2G"));
    CHECK_EQ(speech::fromDictation("K, C, 2, G."), std::string("KC2G."));
    CHECK_EQ(speech::fromDictation("whiskey one alpha whiskey stroke papa"), std::string("W1AW/P"));
    CHECK_EQ(speech::fromDictation("a a seven x"), std::string("AA7X"));
    // "at" before a callsign is @.
    CHECK_EQ(speech::fromDictation("at kilo seven quebec tango hotel thanks for the report"),
             std::string("@K7QTH thanks for the report"));
    CHECK_EQ(speech::fromDictation("at KC2G hello"), std::string("@KC2G hello"));
    // Q codes and 73.
    CHECK_EQ(speech::fromDictation("Q T H is Portland"), std::string("QTH is Portland"));
    CHECK_EQ(speech::fromDictation("seventy three"), std::string("73"));
    CHECK_EQ(speech::fromDictation("good night, seventy-three."), std::string("good night, 73."));
    // Ordinary words with letters and numbers in them stay words.
    CHECK_EQ(speech::fromDictation("I have one more question"), std::string("I have one more question"));
    CHECK_EQ(speech::fromDictation("kilo charlie two golf I think"), std::string("KC2G I think"));
    CHECK_EQ(speech::fromDictation("send it to a kilo seven Q T H"), std::string("send it to a K7QTH"));
    CHECK_EQ(speech::fromDictation("meet at noon"), std::string("meet at noon"));
    CHECK_EQ(speech::fromDictation("see you at 20m"), std::string("see you at 20m"));
    return ragtime_test::finish();
}
