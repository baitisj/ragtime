// The square and subject crops: on made-up pictures with something plain
// to find, a flat picture, and the crop itself.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <random>

#include "Check.h"
#include "ragtime/picture/Crop.h"

using namespace ragtime;
using picture::Image;
using picture::Rect;

namespace
{

// A grey field with a little grain, and a red ball centred at (cx, cy).
Image ball(int width, int height, int cx, int cy, int radius)
{
    Image image = Image::blank(width, height, 3);
    std::mt19937 noise(3);
    std::uniform_int_distribution<int> grain(-4, 4);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
        {
            uint8_t* p = image.row(y) + x * 3;
            const bool in = (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius;
            const int g = grain(noise);
            p[0] = (uint8_t)std::clamp((in ? 210 : 128) + g, 0, 255);
            p[1] = (uint8_t)std::clamp((in ? 40 : 128) + g, 0, 255);
            p[2] = (uint8_t)std::clamp((in ? 30 : 128) + g, 0, 255);
        }
    return image;
}

bool inside(const Rect& r, int width, int height)
{
    return r.x >= 0 && r.y >= 0 && r.width > 0 && r.height > 0 && r.x + r.width <= width && r.y + r.height <= height;
}

bool holds(const Rect& r, int cx, int cy, int radius)
{
    return r.x <= cx - radius && r.y <= cy - radius && r.x + r.width >= cx + radius && r.y + r.height >= cy + radius;
}

} // namespace

int main()
{
    // A wide picture with the ball on the right: the square slides there.
    {
        const Image in = ball(600, 300, 470, 150, 40);
        const Rect sq = picture::squareCrop(in);
        CHECK(inside(sq, 600, 300));
        CHECK_EQ(sq.width, 300);
        CHECK_EQ(sq.height, 300);
        CHECK_EQ(sq.y, 0);
        CHECK(holds(sq, 470, 150, 40));
        CHECK(std::abs(sq.x + 150 - 470) < 40);
        // The subject crop is round the ball, far smaller than the picture.
        const Rect sub = picture::subjectCrop(in);
        CHECK(inside(sub, 600, 300));
        CHECK(holds(sub, 470, 150, 40));
        CHECK((double)sub.width * sub.height < 0.5 * 600 * 300);
        // At least 40% of the shorter side each way, and within 1:2 and 2:1.
        CHECK(sub.width >= 119 && sub.height >= 119);
        CHECK(sub.width <= 2 * sub.height + 1 && sub.height <= 2 * sub.width + 1);
        const Image cut = picture::crop(in, sub);
        CHECK_EQ(cut.width, sub.width);
        CHECK_EQ(cut.height, sub.height);
        CHECK(cut.row(0)[0] == in.row(sub.y)[sub.x * 3]);
    }
    // A tall picture with the ball near the top.
    {
        const Image in = ball(400, 1000, 200, 180, 60);
        const Rect sq = picture::squareCrop(in);
        CHECK(inside(sq, 400, 1000));
        CHECK_EQ(sq.width, 400);
        CHECK_EQ(sq.x, 0);
        CHECK(holds(sq, 200, 180, 60));
        const Rect sub = picture::subjectCrop(in);
        CHECK(holds(sub, 200, 180, 60));
        CHECK(sub.y + sub.height < 600);
    }
    // A big picture works on its small grid.
    {
        const Image in = ball(3000, 2000, 700, 1400, 150);
        CHECK(holds(picture::squareCrop(in), 700, 1400, 150));
        CHECK(holds(picture::subjectCrop(in), 700, 1400, 150));
        int gw = 0, gh = 0;
        const size_t cells = picture::saliency(in, gw, gh).size();
        CHECK_EQ(cells, (size_t)gw * (size_t)gh);
        CHECK_EQ(gw, picture::SALIENCY_SIDE);
    }
    // A flat picture: the middle square, and no subject, so all of it.
    {
        const Image flat = Image::blank(500, 200, 3, 90);
        CHECK(picture::squareCrop(flat) == (Rect{150, 0, 200, 200}));
        CHECK(picture::subjectCrop(flat) == (Rect{0, 0, 500, 200}));
        const Image grey = Image::blank(120, 120, 1, 200);
        CHECK(picture::squareCrop(grey) == (Rect{0, 0, 120, 120}));
        CHECK(picture::subjectCrop(grey) == (Rect{0, 0, 120, 120}));
    }
    // A grey picture finds its subject as a colour one does.
    {
        Image in = Image::blank(300, 200, 1, 40);
        for (int y = 60; y < 100; y++)
            for (int x = 20; x < 70; x++) in.row(y)[x] = 230;
        const Rect sub = picture::subjectCrop(in);
        CHECK(sub.x <= 20 && sub.x + sub.width >= 70 && sub.y <= 60 && sub.y + sub.height >= 100);
        CHECK(sub.x + sub.width < 200);
    }
    // Crops are cut to the picture; nothing comes of nothing.
    {
        const Image in = Image::blank(50, 40, 3, 7);
        const Image cut = picture::crop(in, Rect{30, 30, 100, 100});
        CHECK_EQ(cut.width, 20);
        CHECK_EQ(cut.height, 10);
        CHECK(picture::crop(in, Rect{60, 0, 10, 10}).empty());
        CHECK(picture::crop(Image(), Rect{0, 0, 1, 1}).empty());
        CHECK(picture::squareCrop(Image()) == Rect{});
        CHECK(picture::subjectCrop(Image()) == Rect{});
    }
    return ragtime_test::finish();
}
