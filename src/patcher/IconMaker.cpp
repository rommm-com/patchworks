// Draws the Patchworks icon: a stitched patch on a coloured square. Nothing in it comes from a game.
//
// Usage: patchwerk_icon <folder>
//        Writes <folder>/Patchwerk.iconset/*.png (for iconutil), <folder>/patchwerk.ico and <folder>/icon-256.png.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../image/Picture.h"

namespace {

constexpr int kSamples = 4;                 // per side, for smooth edges
constexpr double kPi = 3.14159265358979323846;
constexpr double kCornerRadius = 0.225;     // of the icon side
constexpr double kPatchHalf = 0.30;
constexpr double kPatchRadius = 0.07;
constexpr double kStitchInset = 0.045;
constexpr double kStitchWidth = 0.011;
constexpr int kStitchCount = 44;
constexpr double kPlusHalf = 0.13;
constexpr double kPlusWidth = 0.045;

struct Rgb {
    double r, g, b;
};

Rgb mix(Rgb a, Rgb b, double t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

// Distance to a rounded square of half side `half` around the origin; negative inside.
double roundedSquare(double x, double y, double half, double radius) {
    const double qx = std::fabs(x) - (half - radius);
    const double qy = std::fabs(y) - (half - radius);
    return std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - radius;
}

// One sample of the icon at (x, y) in -0.5 .. 0.5; alpha 0 outside.
void sample(double x, double y, Rgb& colour, double& alpha) {
    const Rgb top = {0.04, 0.46, 0.43};
    const Rgb bottom = {0.11, 0.30, 0.85};
    const Rgb paper = {0.97, 0.97, 0.95};
    alpha = roundedSquare(x, y, 0.5, kCornerRadius) < 0 ? 1.0 : 0.0;
    colour = mix(top, bottom, y + 0.5);
    if (alpha == 0) return;
    if (roundedSquare(x, y, kPatchHalf, kPatchRadius) < 0) {
        colour = paper;
        const double ring = roundedSquare(x, y, kPatchHalf - kStitchInset, kPatchRadius * 0.6);
        const double angle = std::atan2(y, x);
        const double phase = std::fmod((angle + kPi) / (2 * kPi) * kStitchCount, 1.0);
        if (std::fabs(ring) < kStitchWidth && phase < 0.55) colour = mix(top, bottom, 0.5);
        if ((std::fabs(x) < kPlusWidth / 2 && std::fabs(y) < kPlusHalf) || (std::fabs(y) < kPlusWidth / 2 && std::fabs(x) < kPlusHalf)) colour = mix(top, bottom, 0.5);
    }
}

smas::image::Picture draw(int size) {
    smas::image::Picture picture = smas::image::blank(size, size, 0);
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            double r = 0, g = 0, b = 0, a = 0;
            for (int sy = 0; sy < kSamples; ++sy) {
                for (int sx = 0; sx < kSamples; ++sx) {
                    Rgb colour{};
                    double alpha = 0;
                    sample((px + (sx + 0.5) / kSamples) / size - 0.5, (py + (sy + 0.5) / kSamples) / size - 0.5, colour, alpha);
                    r += colour.r * alpha;
                    g += colour.g * alpha;
                    b += colour.b * alpha;
                    a += alpha;
                }
            }
            const double count = kSamples * kSamples;
            const auto byte = [](double v) { return static_cast<uint32_t>(std::clamp(v * 255.0 + 0.5, 0.0, 255.0)); };
            const double cover = a / count;
            const uint32_t red = a > 0 ? byte(r / a) : 0, green = a > 0 ? byte(g / a) : 0, blue = a > 0 ? byte(b / a) : 0;
            picture.pixels()[py * size + px] = (byte(cover) << 24) | (blue << 16) | (green << 8) | red;
        }
    }
    return picture;
}

void write(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void put16(std::vector<uint8_t>& out, uint32_t v) { out.insert(out.end(), {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)}); }
void put32(std::vector<uint8_t>& out, uint32_t v) { put16(out, v & 0xFFFF); put16(out, v >> 16); }

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "patchwerk_icon <folder>\n");
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    const std::filesystem::path iconset = folder / "Patchwerk.iconset";
    std::filesystem::create_directories(iconset);
    // names iconutil expects: size and the doubled size
    const struct { int points; int scale; } sets[] = {{16, 1}, {16, 2}, {32, 1}, {32, 2}, {128, 1}, {128, 2}, {256, 1}, {256, 2}, {512, 1}, {512, 2}};
    for (const auto& set : sets) {
        const std::string name = "icon_" + std::to_string(set.points) + "x" + std::to_string(set.points) + (set.scale == 2 ? "@2x" : "") + ".png";
        write(iconset / name, smas::image::encodePng(draw(set.points * set.scale)));
    }
    write(folder / "icon-256.png", smas::image::encodePng(draw(256)));
    // a Windows icon with PNG pictures inside
    const int sizes[] = {16, 24, 32, 48, 64, 128, 256};
    std::vector<std::vector<uint8_t>> pictures;
    for (int size : sizes) pictures.push_back(smas::image::encodePng(draw(size)));
    std::vector<uint8_t> ico;
    put16(ico, 0);
    put16(ico, 1);
    put16(ico, static_cast<uint32_t>(pictures.size()));
    uint32_t offset = 6 + 16 * static_cast<uint32_t>(pictures.size());
    for (size_t k = 0; k < pictures.size(); ++k) {
        ico.push_back(sizes[k] == 256 ? 0 : static_cast<uint8_t>(sizes[k]));
        ico.push_back(sizes[k] == 256 ? 0 : static_cast<uint8_t>(sizes[k]));
        ico.insert(ico.end(), {0, 0});
        put16(ico, 1);
        put16(ico, 32);
        put32(ico, static_cast<uint32_t>(pictures[k].size()));
        put32(ico, offset);
        offset += static_cast<uint32_t>(pictures[k].size());
    }
    for (const auto& picture : pictures) ico.insert(ico.end(), picture.begin(), picture.end());
    write(folder / "patchwerk.ico", ico);
    return 0;
}
