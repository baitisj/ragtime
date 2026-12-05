#include "AndroidPictures.h"

#include <algorithm>

#include "ragtime/image/Codec.h"
#include "ragtime/image/CoolChic.h"
#include "ragtime/image/CoolChicEncode.h"
#include "ragtime/picture/Crop.h"
#include "ragtime/picture/Picture.h"

namespace ragtime::android
{
bool picturesAvailable() { return image::available(); }

namespace
{
bool sized(const uint8_t* rgba, int width, int height)
{
    return rgba != nullptr && width > 0 && height > 0 && (uint64_t)width * (uint64_t)height <= 64u * 1024u * 1024u;
}

// RGBA to RGB, alpha laid over white.
picture::Image fromRgba(const uint8_t* rgba, int width, int height)
{
    picture::Image in = picture::Image::blank(width, height, 3);
    for (int y = 0; y < height; y++)
    {
        const uint8_t* from = rgba + (size_t)y * (size_t)width * 4;
        uint8_t* to = in.row(y);
        for (int x = 0; x < width; x++, from += 4, to += 3)
        {
            const int a = from[3];
            for (int k = 0; k < 3; k++) to[k] = (uint8_t)((from[k] * a + 255 * (255 - a) + 127) / 255);
        }
    }
    return in;
}

// Shrunk to fit maxSide, keeping the details (picture::downscale).
picture::Image shrunk(const uint8_t* rgba, int width, int height, int maxSide)
{
    maxSide = std::min(picture::MAX_SIDE, std::max(picture::MIN_SIDE, maxSide));
    int w = 0, h = 0;
    picture::fitWithin(width, height, maxSide, w, h);
    return picture::downscale(fromRgba(rgba, width, height), w, h);
}

// 4 bytes of width, 4 of height (little-endian), then RGBA rows.
std::vector<uint8_t> packed(const picture::Image& image)
{
    std::vector<uint8_t> out(8 + (size_t)image.width * (size_t)image.height * 4);
    for (int k = 0; k < 4; k++)
    {
        out[k] = (uint8_t)((uint32_t)image.width >> (8 * k));
        out[4 + k] = (uint8_t)((uint32_t)image.height >> (8 * k));
    }
    uint8_t* to = out.data() + 8;
    for (int y = 0; y < image.height; y++)
    {
        const uint8_t* from = image.row(y);
        for (int x = 0; x < image.width; x++, from += image.channels, to += 4)
        {
            to[0] = from[0];
            to[1] = from[image.channels >= 3 ? 1 : 0];
            to[2] = from[image.channels >= 3 ? 2 : 0];
            to[3] = 255;
        }
    }
    return out;
}
} // namespace

std::vector<uint8_t> encodePicture(const uint8_t* rgba, int width, int height, int maxSide, uint64_t maxBytes,
                                   std::string& error)
{
    if (!sized(rgba, width, height))
    {
        error = "There is no picture in that";
        return {};
    }
    const picture::Image small = shrunk(rgba, width, height, maxSide);
    image::Coded coded;
    if (!image::encode(small, std::min<uint64_t>(maxBytes, picture::MAX_PICTURE_BYTES), coded, error))
    {
        if (error.empty()) error = "The picture can't be made that small";
        return {};
    }
    return coded.bytes;
}

std::vector<uint8_t> decodePicture(const uint8_t* bytes, size_t length, int maxSide, std::string& error)
{
    picture::Image image;
    if (bytes == nullptr || length == 0) return {};
    maxSide = std::min(picture::MAX_DECODE_SIDE, std::max(1, maxSide));
    // Told apart by the bytes, as the desktop does: a JPEG 2000 codestream,
    // or else a Cool-chic stream. Nothing else from the air is ever decoded.
    const bool ok = picture::isCodestream(bytes, length) ? image::decode(bytes, length, image, error, maxSide)
                                                         : image::coolchicDecode(bytes, length, image, error);
    if (!ok || image.empty()) return {};
    if (image.width > maxSide || image.height > maxSide || (image.channels != 1 && image.channels != 3))
    {
        error = "The picture is too big to show";
        return {};
    }
    return packed(image);
}

std::array<int, 4> cropPicture(const uint8_t* rgba, int width, int height, int mode)
{
    if (!sized(rgba, width, height)) return {0, 0, std::max(0, width), std::max(0, height)};
    if (mode != CROP_SQUARE && mode != CROP_SUBJECT) return {0, 0, width, height};
    const picture::Image in = fromRgba(rgba, width, height);
    const picture::Rect r = mode == CROP_SQUARE ? picture::squareCrop(in) : picture::subjectCrop(in);
    return {r.x, r.y, r.width, r.height};
}

CoolChicFit::CoolChicFit(const uint8_t* rgba, int width, int height, int maxSide, uint64_t maxBytes, int iterations)
{
    if (!sized(rgba, width, height))
    {
        error_ = "There is no picture in that";
        finished_ = true;
        return;
    }
    // The fit takes its own copy of the shrunk picture; this side only
    // reads what it hands over, under the lock.
    thread_ = std::thread([this, image = shrunk(rgba, width, height, maxSide), maxBytes, iterations]() {
        image::CoolChicOptions options;
        options.maxBytes = std::min<uint64_t>(maxBytes, picture::MAX_PICTURE_BYTES);
        if (iterations > 0) options.iterations = iterations;
        image::CoolChicResult made;
        std::string error;
        const bool ok = image::coolchicEncode(
            image, options,
            [this](double done) {
                done_ = done;
                return !cancel_;
            },
            made, error,
            [this](const picture::Image& now) {
                std::vector<uint8_t> shown = packed(now);
                std::lock_guard<std::mutex> hold(lock_);
                preview_ = std::move(shown);
            });
        {
            std::lock_guard<std::mutex> hold(lock_);
            if (ok)
                stream_ = std::move(made.stream);
            else
                error_ = error.empty() ? "Cool-chic could not fit the picture" : error;
        }
        done_ = 1.0;
        finished_ = true;
    });
}

CoolChicFit::~CoolChicFit()
{
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

std::vector<uint8_t> CoolChicFit::preview()
{
    std::lock_guard<std::mutex> hold(lock_);
    std::vector<uint8_t> out;
    out.swap(preview_);
    return out;
}

std::vector<uint8_t> CoolChicFit::result(std::string& error)
{
    if (!finished_) return {};
    std::lock_guard<std::mutex> hold(lock_);
    error = error_;
    return stream_;
}
} // namespace ragtime::android
