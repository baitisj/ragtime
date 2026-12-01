#ifndef RAGTIME_ANDROID_PICTURES_H
#define RAGTIME_ANDROID_PICTURES_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ragtime::android
{
// Inline pictures for the Android app, over the desktop's own codecs
// (image/): what goes on the air is a JPEG 2000 codestream (kind 0x01), and
// what comes from it is that or a Cool-chic stream (0x02), nothing else.
// The picture an operator picks is read by Android (JPEG, PNG, WebP,
// HEIF...) and handed over as pixels.
//
// None of this needs an AndroidClient or its worker: decoding a Cool-chic
// picture takes seconds, and must not hold the link up.

// This build can make and show pictures (false with -DRAGTIME_PICTURES=OFF).
bool picturesAvailable();

// Pixels are RGBA, 8 bits each, rows from the top; alpha is laid over white.
// The picture is shrunk to fit maxSide on its longer side, keeping the
// details a plain average loses (picture::downscale), and coded as a
// progressive JPEG 2000 codestream of at most maxBytes, so any first part
// of it shows the whole picture, softer. Empty, with the reason, if it
// can't be made that small.
std::vector<uint8_t> encodePicture(const uint8_t* rgba, int width, int height, int maxSide, uint64_t maxBytes,
                                   std::string& error);

// A picture's bytes, or as many as have come, to pixels: 4 bytes of width
// and 4 of height (little-endian), then RGBA rows from the top. Empty,
// with the reason, when there is no picture in them yet, they are neither
// kind, or the picture is bigger than maxSide either way.
std::vector<uint8_t> decodePicture(const uint8_t* bytes, size_t length, int maxSide, std::string& error);

// The sheet's crops, each one tap: CROP_SQUARE is the biggest square slid
// to where the picture is busiest, CROP_SUBJECT a box round its subject
// (picture::squareCrop, picture::subjectCrop). x, y, width and height in
// the pixels given; the whole picture for any other mode.
constexpr int CROP_WHOLE = 0;
constexpr int CROP_SQUARE = 1;
constexpr int CROP_SUBJECT = 2;
std::array<int, 4> cropPicture(const uint8_t* rgba, int width, int height, int mode);

// A Cool-chic picture being fitted, on a thread of its own: minutes of CPU
// for a phone, so the app runs it while its foreground service keeps the
// phone awake and shows how far it has got. The pixels are shrunk as
// encodePicture shrinks them, and the stream is at most maxBytes.
// iterations 0 is the encoder's own (CoolChicOptions); the tests ask for
// fewer. Dropping it cancels the fit and waits for its thread, a step or
// two.
class CoolChicFit
{
  public:
    CoolChicFit(const uint8_t* rgba, int width, int height, int maxSide, uint64_t maxBytes, int iterations = 0);
    ~CoolChicFit();
    CoolChicFit(const CoolChicFit&) = delete;
    CoolChicFit& operator=(const CoolChicFit&) = delete;

    // How far it has got, 0 to 1.
    double done() const { return done_; }
    bool finished() const { return finished_; }
    // The picture as the fit has it now, as decodePicture gives one: empty
    // when nothing has changed since it was last asked for.
    std::vector<uint8_t> preview();
    // Once finished: the stream, or empty with the reason ("cancelled" when
    // it was).
    std::vector<uint8_t> result(std::string& error);
    void cancel() { cancel_ = true; }

  private:
    std::atomic<double> done_{0.0};
    std::atomic<bool> finished_{false};
    std::atomic<bool> cancel_{false};
    std::mutex lock_;
    std::vector<uint8_t> preview_;
    std::vector<uint8_t> stream_;
    std::string error_;
    std::thread thread_;
};
} // namespace ragtime::android
#endif
