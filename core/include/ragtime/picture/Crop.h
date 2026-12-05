// Crops for a picture before it is sent, each one tap in Raggety's picture
// sheet: the biggest square, slid along the picture's long side to where
// the most is going on, and a crop to the subject. Neither knows what is
// in the picture. Both go by where it is busy: edges, colours unlike the
// rest, and a little by the middle, where people point a camera.
#ifndef RAGTIME_PICTURE_CROP_H
#define RAGTIME_PICTURE_CROP_H

#include <vector>

#include "ragtime/picture/Picture.h"

namespace ragtime
{
namespace picture
{

// A part of a picture, in its pixels.
struct Rect
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool operator==(const Rect& o) const { return x == o.x && y == o.y && width == o.width && height == o.height; }
};

// How busy each part of the picture is, on a grid of at most SALIENCY_SIDE
// cells along its longer side: the edges' strength plus each cell's
// distance in colour from the picture's mean, each scaled to 0..1, then
// weighted towards the middle and blurred. Row by row, gridWidth across.
constexpr int SALIENCY_SIDE = 64;
std::vector<float> saliency(const Image& in, int& gridWidth, int& gridHeight);

// The biggest square in the picture (its shorter side each way), slid
// along the longer side to where what stands out from the background (the
// saliency over its median) sums most, weighed more near the square's own
// middle, so the subject ends up in the middle; a picture with nothing
// standing out anywhere gets the middle.
Rect squareCrop(const Image& in);

// A box round the subject: where the saliency above the picture's own
// background (its median) lies, from the 8th to the 92nd hundredth of it
// each way, with a margin of a tenth on each side. At least
// SUBJECT_MIN_SHARE of the picture's shorter side each way, no narrower
// than 1:2 nor wider than 2:1, and inside the picture. A picture with no
// subject to find comes back whole.
constexpr double SUBJECT_MIN_SHARE = 0.4;
Rect subjectCrop(const Image& in);

// That part of the picture, cut to fit inside it.
Image crop(const Image& in, const Rect& part);

} // namespace picture
} // namespace ragtime

#endif
