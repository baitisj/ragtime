// Plain UTF-8 text from a station that isn't speaking Ragtime (issue #274;
// docs/PROTOCOL.md, "Plain text"): a terminal or another chat client on
// the far end of a session, or a frame of text heard on the D2G group.
// What it sends is cleaned for the screen and cut into lines; nothing of
// it is ever read as a record.
#ifndef RAGTIME_TEXT_PLAIN_TEXT_H
#define RAGTIME_TEXT_PLAIN_TEXT_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ragtime
{
namespace text
{

// The bytes as text to show: each run of bytes that isn't UTF-8 becomes
// one U+FFFD, and control characters (C0, DEL and C1) other than tab go.
std::string cleanPlain(const uint8_t* bytes, size_t length);
inline std::string cleanPlain(const std::string& bytes)
{
    return cleanPlain(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

// A frame worth showing as text: all of it UTF-8, something in it to read,
// and no more than one byte in ten a control character other than tab, CR
// or LF.
bool looksLikePlainText(const uint8_t* bytes, size_t length);
inline bool looksLikePlainText(const std::vector<uint8_t>& bytes)
{
    return looksLikePlainText(bytes.data(), bytes.size());
}

// A plain text stream cut into lines: at LF, CR LF or a lone CR; at
// MAX_LINE bytes (on a character's edge) for a line that runs on; and a
// part line that has had nothing more for IDLE_MS. Lines are cleaned
// (cleanPlain) and blank ones dropped. A stream whose first SNIFF_BYTES
// (or first line, if shorter) are more than a quarter control bytes or
// bytes that aren't UTF-8 is binary: no line is given, and nothing more
// is taken from it.
class PlainLines
{
public:
    static constexpr size_t MAX_LINE = 1024;
    static constexpr uint64_t IDLE_MS = 2000;
    static constexpr size_t SNIFF_BYTES = 64;

    void feed(const uint8_t* bytes, size_t length, uint64_t nowMs);
    void feed(const std::vector<uint8_t>& bytes, uint64_t nowMs) { feed(bytes.data(), bytes.size(), nowMs); }
    // A part line quiet for IDLE_MS becomes a line.
    void tick(uint64_t nowMs);
    // The part line becomes a line now (the end of a frame).
    void flush();
    // The lines that have come, once the stream is known not to be binary.
    std::vector<std::string> take();
    // The stream has shown itself to be binary.
    bool binary() const { return binary_; }
    // Bytes taken in so far, binary or not.
    uint64_t bytes() const { return bytes_; }
    void reset();

private:
    void endLine();
    void decide();

    std::string partial_;           // the line still coming, raw
    std::vector<std::string> lines_;
    std::vector<uint8_t> sniff_;    // the stream's first bytes, to tell text from binary
    bool decided_ = false;
    bool binary_ = false;
    bool lastCr_ = false;
    uint64_t lastMs_ = 0;
    uint64_t bytes_ = 0;
};

} // namespace text
} // namespace ragtime

#endif
