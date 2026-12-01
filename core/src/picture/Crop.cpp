#include "ragtime/picture/Crop.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ragtime
{
namespace picture
{

namespace
{

// A 3 × 3 box blur, the edges repeated.
void blur(std::vector<float>& s, int w, int h)
{
    std::vector<float> out(s.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            float sum = 0.0f;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                {
                    const int xx = std::min(w - 1, std::max(0, x + dx)), yy = std::min(h - 1, std::max(0, y + dy));
                    sum += s[(size_t)yy * (size_t)w + (size_t)xx];
                }
            out[(size_t)y * (size_t)w + (size_t)x] = sum / 9.0f;
        }
    s.swap(out);
}

void scaleToOne(std::vector<float>& v)
{
    const float most = v.empty() ? 0.0f : *std::max_element(v.begin(), v.end());
    if (most > 0.0f)
        for (float& f : v) f /= most;
}

float median(std::vector<float> v)
{
    if (v.empty()) return 0.0f;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

// Where along a profile of cells, in cells (fractions too), the running sum
// first reaches share of the whole.
double quantile(const std::vector<double>& profile, double whole, double share)
{
    const double want = whole * share;
    double sum = 0.0;
    for (size_t i = 0; i < profile.size(); i++)
    {
        if (profile[i] > 0.0 && sum + profile[i] >= want)
            return (double)i + std::min(1.0, std::max(0.0, (want - sum) / profile[i]));
        sum += profile[i];
    }
    return (double)profile.size();
}

// A span of length within 0..whole, round centre, grown to at least least
// and pushed back inside.
void place(double centre, double length, double least, int whole, int& start, int& size)
{
    length = std::min((double)whole, std::max(length, least));
    size = std::max(1, std::min(whole, (int)std::lround(length)));
    start = (int)std::lround(centre - size / 2.0);
    start = std::max(0, std::min(whole - size, start));
}

} // namespace

std::vector<float> saliency(const Image& in, int& gridWidth, int& gridHeight)
{
    gridWidth = gridHeight = 0;
    if (in.empty() || in.channels < 1) return {};
    fitWithin(in.width, in.height, SALIENCY_SIDE, gridWidth, gridHeight);
    // An area average: the grid sees each cell's colour, not its detail.
    const Image small = downscale(in, gridWidth, gridHeight, 0.0);
    gridWidth = small.width;
    gridHeight = small.height;
    const int w = gridWidth, h = gridHeight, c = small.channels;
    const size_t n = (size_t)w * (size_t)h;
    std::vector<float> rgb(n * 3), luma(n);
    double mean[3] = {0.0, 0.0, 0.0};
    for (int y = 0; y < h; y++)
    {
        const uint8_t* p = small.row(y);
        for (int x = 0; x < w; x++, p += c)
        {
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            for (int k = 0; k < 3; k++)
            {
                rgb[i * 3 + (size_t)k] = (float)p[c >= 3 ? k : 0];
                mean[k] += rgb[i * 3 + (size_t)k];
            }
            luma[i] = 0.299f * rgb[i * 3] + 0.587f * rgb[i * 3 + 1] + 0.114f * rgb[i * 3 + 2];
        }
    }
    for (double& m : mean) m /= (double)n;
    // Edges: the Sobel operator's strength on the grey.
    std::vector<float> edges(n), colour(n);
    auto at = [&](int x, int y) {
        return luma[(size_t)std::min(h - 1, std::max(0, y)) * (size_t)w + (size_t)std::min(w - 1, std::max(0, x))];
    };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            const float gx = at(x + 1, y - 1) + 2 * at(x + 1, y) + at(x + 1, y + 1) - at(x - 1, y - 1) -
                             2 * at(x - 1, y) - at(x - 1, y + 1);
            const float gy = at(x - 1, y + 1) + 2 * at(x, y + 1) + at(x + 1, y + 1) - at(x - 1, y - 1) -
                             2 * at(x, y - 1) - at(x + 1, y - 1);
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            edges[i] = std::sqrt(gx * gx + gy * gy);
            double d = 0.0;
            for (int k = 0; k < 3; k++) d += (rgb[i * 3 + (size_t)k] - mean[k]) * (rgb[i * 3 + (size_t)k] - mean[k]);
            colour[i] = (float)std::sqrt(d);
        }
    scaleToOne(edges);
    scaleToOne(colour);
    std::vector<float> s(n);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            // The middle a little favoured: 1 there, 0.7 in the corners.
            const double dx = ((double)x + 0.5) / w - 0.5, dy = ((double)y + 0.5) / h - 0.5;
            const double prior = 1.0 - 0.3 * (dx * dx + dy * dy) / 0.5;
            s[i] = (float)((0.5 * edges[i] + 0.5 * colour[i]) * prior);
        }
    blur(s, w, h);
    blur(s, w, h);
    return s;
}

Rect squareCrop(const Image& in)
{
    Rect whole{0, 0, std::max(0, in.width), std::max(0, in.height)};
    if (in.empty() || in.width == in.height) return whole;
    int gw = 0, gh = 0;
    const std::vector<float> s = saliency(in, gw, gh);
    const float background = median(s);
    const bool wide = in.width > in.height;
    const int side = std::min(in.width, in.height), length = wide ? in.width : in.height;
    const int cells = wide ? gw : gh;
    // What stands out from the background, summed across the short side,
    // cell by cell along the long one.
    std::vector<double> profile((size_t)cells, 0.0);
    for (int y = 0; y < gh; y++)
        for (int x = 0; x < gw; x++)
            profile[(size_t)(wide ? x : y)] += std::max(0.0f, s[(size_t)y * (size_t)gw + (size_t)x] - background);
    const double cell = (double)length / cells, half = side / 2.0;
    // A square scores what it holds, weighed more near its own middle, so
    // the busy part ends up in the middle of it, not just inside it.
    auto score = [&](int p) {
        double sum = 0.0;
        for (int i = 0; i < cells; i++)
        {
            const double off = std::fabs(((double)i + 0.5) * cell - (p + half));
            if (off < half) sum += profile[(size_t)i] * (1.0 - 0.5 * off / half);
        }
        return sum;
    };
    const int room = length - side, stride = std::max(1, room / 512), middle = room / 2;
    int best = middle;
    double bestSum = score(middle);
    for (int p = 0; p <= room; p += stride)
    {
        const double sum = score(p);
        const double margin = 1e-9 * std::max(1.0, std::fabs(bestSum));
        const bool nearer = std::abs(p - middle) < std::abs(best - middle);
        if (sum > bestSum + margin || (std::fabs(sum - bestSum) <= margin && nearer))
        {
            best = p;
            bestSum = sum;
        }
    }
    return wide ? Rect{best, 0, side, side} : Rect{0, best, side, side};
}

Rect subjectCrop(const Image& in)
{
    Rect whole{0, 0, std::max(0, in.width), std::max(0, in.height)};
    if (in.empty()) return whole;
    int gw = 0, gh = 0;
    std::vector<float> s = saliency(in, gw, gh);
    if (s.empty()) return whole;
    // What stands out from the picture's own background.
    const float background = median(s);
    std::vector<double> across((size_t)gw, 0.0), down((size_t)gh, 0.0);
    double total = 0.0;
    float most = 0.0f;
    for (int y = 0; y < gh; y++)
        for (int x = 0; x < gw; x++)
        {
            const float e = std::max(0.0f, s[(size_t)y * (size_t)gw + (size_t)x] - background);
            across[(size_t)x] += e;
            down[(size_t)y] += e;
            total += e;
            most = std::max(most, e);
        }
    // Nothing stands out: no subject to crop to.
    if (total <= 0.0 || most < 0.05f) return whole;
    const double sx = (double)in.width / gw, sy = (double)in.height / gh;
    const double x0 = quantile(across, total, 0.08) * sx, x1 = quantile(across, total, 0.92) * sx;
    const double y0 = quantile(down, total, 0.08) * sy, y1 = quantile(down, total, 0.92) * sy;
    double bw = (x1 - x0) * 1.2, bh = (y1 - y0) * 1.2;
    const double least = SUBJECT_MIN_SHARE * std::min(in.width, in.height);
    bw = std::max(bw, least);
    bh = std::max(bh, least);
    if (bw > 2.0 * bh) bh = bw / 2.0;
    if (bh > 2.0 * bw) bw = bh / 2.0;
    Rect r;
    place((x0 + x1) / 2.0, bw, least, in.width, r.x, r.width);
    place((y0 + y1) / 2.0, bh, least, in.height, r.y, r.height);
    return r;
}

Image crop(const Image& in, const Rect& part)
{
    if (in.empty()) return Image();
    const int x0 = std::max(0, std::min(in.width, part.x)), y0 = std::max(0, std::min(in.height, part.y));
    const int x1 = std::max(x0, std::min(in.width, part.x + part.width));
    const int y1 = std::max(y0, std::min(in.height, part.y + part.height));
    if (x1 <= x0 || y1 <= y0) return Image();
    Image out = Image::blank(x1 - x0, y1 - y0, in.channels);
    const size_t bytes = (size_t)(x1 - x0) * (size_t)in.channels;
    for (int y = y0; y < y1; y++) std::memcpy(out.row(y - y0), in.row(y) + (size_t)x0 * (size_t)in.channels, bytes);
    return out;
}

} // namespace picture
} // namespace ragtime
