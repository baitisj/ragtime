// Plain text from a station that isn't speaking Ragtime (issue #274):
// cleaning it for the screen, telling a text frame from another kind,
// and cutting a stream into lines (LF, CR LF, a lone CR, the idle time,
// the longest line, and a stream that is binary).
#include <cstdint>
#include <string>
#include <vector>

#include "Check.h"
#include "ragtime/text/PlainText.h"

using namespace ragtime;
using text::PlainLines;

namespace
{

std::vector<uint8_t> bytesOf(const std::string& s)
{
    return std::vector<uint8_t>(s.begin(), s.end());
}

void testCleaning()
{
    CHECK_EQ(text::cleanPlain(std::string("plain words")), std::string("plain words"));
    // Tabs stay; other control characters, DEL and C1 go.
    CHECK_EQ(text::cleanPlain(std::string("a\tb\x07" "c\x7F" "d\xC2\x85" "e")), std::string("a\tbcde"));
    // A run of bytes that aren't UTF-8 is one U+FFFD.
    CHECK_EQ(text::cleanPlain(std::string("bad\xFF\xFE!")), std::string("bad\xEF\xBF\xBD!"));
    // Overlong forms and surrogates aren't UTF-8 either.
    CHECK_EQ(text::cleanPlain(std::string("\xC0\xAF")), std::string("\xEF\xBF\xBD"));
    CHECK_EQ(text::cleanPlain(std::string("\xED\xA0\x80")), std::string("\xEF\xBF\xBD"));
    // Characters past ASCII pass, a character cut short doesn't.
    CHECK_EQ(text::cleanPlain(std::string("73 \xE2\x80\x94 \xF0\x9F\x93\xBB")),
             std::string("73 \xE2\x80\x94 \xF0\x9F\x93\xBB"));
    CHECK_EQ(text::cleanPlain(std::string("cut \xE2\x80")), std::string("cut \xEF\xBF\xBD"));
}

void testFramesThatReadAsText()
{
    CHECK(text::looksLikePlainText(bytesOf("CQ CQ de W1AW\r\n")));
    CHECK(text::looksLikePlainText(bytesOf("gr\xC3\xBC\xC3\x9F" "e")));
    CHECK(!text::looksLikePlainText(bytesOf("")));
    CHECK(!text::looksLikePlainText(bytesOf("   \r\n")));
    // Ragtime's frames open with 0xA0, never the first byte of UTF-8.
    CHECK(!text::looksLikePlainText(std::vector<uint8_t>{0xA0, 'h', 'i'}));
    CHECK(!text::looksLikePlainText(std::vector<uint8_t>{'h', 'i', 0xFF}));
    // One control byte in ten is let by; more isn't.
    CHECK(text::looksLikePlainText(bytesOf("123456789\x01")));
    CHECK(!text::looksLikePlainText(bytesOf("12345678\x01\x02")));
}

void testLines()
{
    PlainLines lines;
    std::vector<uint8_t> in = bytesOf("hello\nworld\r\nlone\rpart");
    lines.feed(in, 1000);
    std::vector<std::string> got = lines.take();
    CHECK(got.size() == 3);
    if (got.size() == 3)
    {
        CHECK_EQ(got[0], std::string("hello"));
        CHECK_EQ(got[1], std::string("world"));
        CHECK_EQ(got[2], std::string("lone"));
    }
    // A part line waits, and comes together across feeds.
    lines.feed(bytesOf(" of a line"), 1500);
    lines.tick(1500 + PlainLines::IDLE_MS - 1);
    CHECK(lines.take().empty());
    lines.tick(1500 + PlainLines::IDLE_MS);
    got = lines.take();
    CHECK(got.size() == 1 && got[0] == "part of a line");

    // CR LF split across two feeds is one line break; blank lines and
    // trailing blanks go.
    lines.feed(bytesOf("split\r"), 5000);
    lines.feed(bytesOf("\n\n  \nnext  \n"), 5000);
    got = lines.take();
    CHECK(got.size() == 2 && got[0] == "split" && got[1] == "next");

    // flush() ends the part line now.
    lines.feed(bytesOf("end of frame"), 6000);
    lines.flush();
    got = lines.take();
    CHECK(got.size() == 1 && got[0] == "end of frame");
}

void testTheLongestLine()
{
    PlainLines lines;
    std::string longer(PlainLines::MAX_LINE + 476, 'y');
    lines.feed(bytesOf(longer + "\n"), 0);
    std::vector<std::string> got = lines.take();
    CHECK(got.size() == 2);
    if (got.size() == 2)
    {
        CHECK_EQ(got[0].size(), PlainLines::MAX_LINE);
        CHECK_EQ(got[1].size(), (size_t)476);
    }
    // A character astride the limit waits for the next line, whole.
    PlainLines astride;
    std::string text(PlainLines::MAX_LINE - 1, 'z');
    text += "\xE2\x80\x94tail\n";
    astride.feed(bytesOf(text), 0);
    got = astride.take();
    CHECK(got.size() == 2);
    if (got.size() == 2)
    {
        CHECK_EQ(got[0], std::string(PlainLines::MAX_LINE - 1, 'z'));
        CHECK_EQ(got[1], std::string("\xE2\x80\x94tail"));
    }
}

void testABinaryStream()
{
    PlainLines lines;
    std::vector<uint8_t> junk;
    for (int i = 0; i < 100; i++) junk.push_back((uint8_t)(i * 37));
    lines.feed(junk, 0);
    CHECK(lines.binary());
    CHECK(lines.take().empty());
    lines.feed(bytesOf("now some text\n"), 10);
    CHECK(lines.take().empty());
    CHECK_EQ(lines.bytes(), (uint64_t)100);

    // A short first line is judged on its own.
    PlainLines shortBinary;
    shortBinary.feed(std::vector<uint8_t>{0x01, 0x02, 0x03, 'a', '\n'}, 0);
    CHECK(shortBinary.binary());
    PlainLines shortText;
    shortText.feed(bytesOf("hi\n"), 0);
    CHECK(!shortText.binary());
    CHECK(shortText.take().size() == 1);

    // Text with a few odd bytes in its first 64 is still text.
    PlainLines mostly;
    std::string first = "QST de W1AW: the net meets at 0100 UTC on 14.105";
    first += "\x07\xFF";
    first += std::string(20, '.');
    mostly.feed(bytesOf(first + "\n"), 0);
    CHECK(!mostly.binary());
    std::vector<std::string> got = mostly.take();
    CHECK(got.size() == 1 && got[0].find("\xEF\xBF\xBD") != std::string::npos);

    // reset() starts again.
    lines.reset();
    lines.feed(bytesOf("fresh\n"), 0);
    CHECK(!lines.binary() && lines.take().size() == 1);
}

} // namespace

int main()
{
    testCleaning();
    testFramesThatReadAsText();
    testLines();
    testTheLongestLine();
    testABinaryStream();
    return ragtime_test::finish();
}
