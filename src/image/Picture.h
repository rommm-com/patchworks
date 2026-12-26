#ifndef SMAS_IMAGE_PICTURE_H
#define SMAS_IMAGE_PICTURE_H

#include <cstdint>
#include <string>
#include <vector>

namespace smas {
namespace image {

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;

    bool empty() const { return width <= 0 || height <= 0; }
    uint32_t* pixels() { return reinterpret_cast<uint32_t*>(rgba.data()); }
    const uint32_t* pixels() const { return reinterpret_cast<const uint32_t*>(rgba.data()); }
};

Picture blank(int width, int height, uint32_t color = 0);
// The part of an RGBA image, cut to where there is one.
Picture crop(const std::vector<uint8_t>& rgba, int width, int height, int left, int top, int cropWidth, int cropHeight);
// Whole-numbered enlargement.
Picture enlarge(const Picture& picture, int factor);
// The picture with no side longer than `most`, each of its points the mean of those it stands for.
Picture shrink(const Picture& picture, int most);
// Draws a picture with its transparency onto another.
void draw(Picture& onto, const Picture& picture, int left, int top);

// The picture as a PNG file. Transparent parts stay transparent.
std::vector<uint8_t> encodePng(const Picture& picture);
// The same with no side longer than `most` and in no more than `bytes`; the picture is made smaller until it fits.
std::vector<uint8_t> encodeSmallPng(const Picture& picture, int most, size_t bytes);
// Non-interlaced PNG, 8 bits per channel or 1/2/4-bit grayscale and indexed color.
Picture decodePng(const std::vector<uint8_t>& file);
std::string encodeBase64(const std::vector<uint8_t>& bytes);

} // namespace image
} // namespace smas

#endif // SMAS_IMAGE_PICTURE_H
