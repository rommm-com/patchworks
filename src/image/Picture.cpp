#include "Picture.h"

#include <zlib.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace smas {
namespace image {

namespace {

void appendLong(std::vector<uint8_t>& out, uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(value >> shift));
}

void appendChunk(std::vector<uint8_t>& out, const char* kind, const std::vector<uint8_t>& data) {
    appendLong(out, static_cast<uint32_t>(data.size()));
    const size_t start = out.size();
    out.insert(out.end(), kind, kind + 4);
    out.insert(out.end(), data.begin(), data.end());
    appendLong(out, static_cast<uint32_t>(crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}

} // namespace

Picture blank(int width, int height, uint32_t color) {
    Picture picture;
    picture.width = width;
    picture.height = height;
    picture.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    std::fill(picture.pixels(), picture.pixels() + static_cast<size_t>(width) * static_cast<size_t>(height), color);
    return picture;
}

Picture crop(const std::vector<uint8_t>& rgba, int width, int height, int left, int top, int cropWidth, int cropHeight) {
    const int x0 = std::max(0, left), y0 = std::max(0, top);
    const int x1 = std::min(width, left + cropWidth), y1 = std::min(height, top + cropHeight);
    if (x1 <= x0 || y1 <= y0 || rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4) return {};
    Picture part = blank(x1 - x0, y1 - y0);
    for (int y = y0; y < y1; ++y) {
        std::memcpy(part.rgba.data() + static_cast<size_t>(y - y0) * static_cast<size_t>(part.width) * 4,
                    rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x0)) * 4, static_cast<size_t>(part.width) * 4);
    }
    return part;
}

Picture enlarge(const Picture& picture, int factor) {
    if (factor <= 1 || picture.empty()) return picture;
    Picture large = blank(picture.width * factor, picture.height * factor);
    for (int y = 0; y < large.height; ++y) {
        for (int x = 0; x < large.width; ++x) {
            large.pixels()[static_cast<size_t>(y) * static_cast<size_t>(large.width) + static_cast<size_t>(x)] =
                picture.pixels()[static_cast<size_t>(y / factor) * static_cast<size_t>(picture.width) + static_cast<size_t>(x / factor)];
        }
    }
    return large;
}

Picture shrink(const Picture& picture, int most) {
    const int longest = std::max(picture.width, picture.height);
    if (picture.empty() || most <= 0 || longest <= most) return picture;
    const auto scaled = [&](int side) { return std::max(1, static_cast<int>(static_cast<int64_t>(side) * most / longest)); };
    Picture small = blank(scaled(picture.width), scaled(picture.height));
    const auto from = [](int at, int side, int sides) { return static_cast<int>(static_cast<int64_t>(at) * sides / side); };
    for (int y = 0; y < small.height; ++y) {
        const int top = from(y, small.height, picture.height), bottom = std::max(top + 1, from(y + 1, small.height, picture.height));
        for (int x = 0; x < small.width; ++x) {
            const int left = from(x, small.width, picture.width), right = std::max(left + 1, from(x + 1, small.width, picture.width));
            uint64_t sum[4] = {};
            for (int v = top; v < bottom; ++v) {
                const uint8_t* point = &picture.rgba[(static_cast<size_t>(v) * static_cast<size_t>(picture.width) + static_cast<size_t>(left)) * 4];
                for (int u = left; u < right; ++u, point += 4) {
                    for (int part = 0; part < 3; ++part) sum[part] += uint64_t{point[part]} * point[3];     // what is transparent has no colour
                    sum[3] += point[3];
                }
            }
            uint8_t* point = &small.rgba[(static_cast<size_t>(y) * static_cast<size_t>(small.width) + static_cast<size_t>(x)) * 4];
            const uint64_t points = static_cast<uint64_t>(bottom - top) * static_cast<uint64_t>(right - left);
            for (int part = 0; part < 3 && sum[3] > 0; ++part) point[part] = static_cast<uint8_t>((sum[part] + sum[3] / 2) / sum[3]);
            point[3] = static_cast<uint8_t>((sum[3] + points / 2) / points);
        }
    }
    return small;
}

void draw(Picture& onto, const Picture& picture, int left, int top) {
    for (int y = 0; y < picture.height; ++y) {
        for (int x = 0; x < picture.width; ++x) {
            const int toX = left + x, toY = top + y;
            if (toX < 0 || toY < 0 || toX >= onto.width || toY >= onto.height) continue;
            const uint32_t color = picture.pixels()[static_cast<size_t>(y) * static_cast<size_t>(picture.width) + static_cast<size_t>(x)];
            if ((color >> 24) == 0) continue;
            onto.pixels()[static_cast<size_t>(toY) * static_cast<size_t>(onto.width) + static_cast<size_t>(toX)] = color | 0xFF000000u;
        }
    }
}

std::vector<uint8_t> encodePng(const Picture& picture) {
    if (picture.empty()) return {};
    const size_t stride = static_cast<size_t>(picture.width) * 4;
    std::vector<uint8_t> raw;
    raw.reserve((stride + 1) * static_cast<size_t>(picture.height));
    for (int y = 0; y < picture.height; ++y) {
        raw.push_back(0);   // line without a filter
        const auto line = picture.rgba.begin() + static_cast<std::ptrdiff_t>(stride * static_cast<size_t>(y));
        raw.insert(raw.end(), line, line + static_cast<std::ptrdiff_t>(stride));
    }
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> packed(size);
    if (compress2(packed.data(), &size, raw.data(), static_cast<uLong>(raw.size()), Z_BEST_COMPRESSION) != Z_OK) return {};
    packed.resize(size);

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> header;
    appendLong(header, static_cast<uint32_t>(picture.width));
    appendLong(header, static_cast<uint32_t>(picture.height));
    for (uint8_t value : {8, 6, 0, 0, 0}) header.push_back(value);   // 8 bits, RGBA, no interlace
    appendChunk(out, "IHDR", header);
    appendChunk(out, "IDAT", packed);
    appendChunk(out, "IEND", {});
    return out;
}

std::vector<uint8_t> encodeSmallPng(const Picture& picture, int most, size_t bytes) {
    std::vector<uint8_t> png;
    for (int side = most; side > 0; side = side * 3 / 4) {
        png = encodePng(shrink(picture, side));
        if (png.size() <= bytes) return png;
    }
    return {};
}

Picture decodePng(const std::vector<uint8_t>& file) {
    constexpr size_t kSignatureBytes = 8;
    constexpr int kLargest = 4096;
    if (file.size() < kSignatureBytes || file[1] != 'P' || file[2] != 'N' || file[3] != 'G') return {};
    const auto longAt = [&](size_t at) { return (static_cast<uint32_t>(file[at]) << 24) | (static_cast<uint32_t>(file[at + 1]) << 16) | (static_cast<uint32_t>(file[at + 2]) << 8) | file[at + 3]; };
    int width = 0, height = 0, depth = 0, kind = 0;
    std::vector<uint8_t> packed, table, alpha;
    for (size_t at = kSignatureBytes; at + 12 <= file.size();) {
        const size_t size = longAt(at);
        if (size > file.size() - at - 12) return {};
        const std::string name(file.begin() + static_cast<std::ptrdiff_t>(at + 4), file.begin() + static_cast<std::ptrdiff_t>(at + 8));
        const auto begin = file.begin() + static_cast<std::ptrdiff_t>(at + 8);
        const auto end = begin + static_cast<std::ptrdiff_t>(size);
        if (name == "IHDR" && size >= 13) {
            width = static_cast<int>(longAt(at + 8));
            height = static_cast<int>(longAt(at + 12));
            depth = file[at + 16];
            kind = file[at + 17];
            if (file[at + 20] != 0) return {};   // interlaced
        } else if (name == "PLTE") {
            table.assign(begin, end);
        } else if (name == "tRNS") {
            alpha.assign(begin, end);
        } else if (name == "IDAT") {
            packed.insert(packed.end(), begin, end);
        }
        at += size + 12;
    }
    const int channels = kind == 0 || kind == 3 ? 1 : kind == 2 ? 3 : kind == 4 ? 2 : kind == 6 ? 4 : 0;
    const bool narrow = (kind == 0 || kind == 3) && (depth == 1 || depth == 2 || depth == 4);
    if (width <= 0 || height <= 0 || width > kLargest || height > kLargest || channels == 0 || (depth != 8 && !narrow)) return {};
    const unsigned maximum = (1u << depth) - 1;
    if (kind == 0 && !alpha.empty() && (alpha.size() != 2 || alpha[0] != 0 || alpha[1] > maximum)) return {};
    const size_t stride = (static_cast<size_t>(width) * static_cast<size_t>(channels * depth) + 7) / 8;
    std::vector<uint8_t> raw((stride + 1) * static_cast<size_t>(height));
    uLongf size = static_cast<uLongf>(raw.size());
    if (uncompress(raw.data(), &size, packed.data(), static_cast<uLong>(packed.size())) != Z_OK || size != raw.size()) return {};

    // Each line says how it was predicted from its neighbours.
    const size_t step = static_cast<size_t>(std::max(1, channels * depth / 8));
    std::vector<uint8_t> before(stride, 0);
    Picture picture = blank(width, height);
    for (int y = 0; y < height; ++y) {
        uint8_t* line = raw.data() + static_cast<size_t>(y) * (stride + 1);
        const uint8_t filter = *line++;
        for (size_t k = 0; k < stride; ++k) {
            const int left = k >= step ? line[k - step] : 0, up = before[k], corner = k >= step ? before[k - step] : 0;
            int guess = 0;
            if (filter == 1) guess = left;
            else if (filter == 2) guess = up;
            else if (filter == 3) guess = (left + up) / 2;
            else if (filter == 4) {
                const int base = left + up - corner;
                const int a = std::abs(base - left), b = std::abs(base - up), c = std::abs(base - corner);
                guess = a <= b && a <= c ? left : b <= c ? up : corner;
            }
            line[k] = static_cast<uint8_t>(line[k] + guess);
        }
        for (int x = 0; x < width; ++x) {
            uint8_t color[4] = {0, 0, 0, 255};
            if (kind == 0 || kind == 3) {
                const size_t bit = static_cast<size_t>(x * depth);
                const unsigned sample = (line[bit / 8] >> (8 - depth - static_cast<int>(bit % 8))) & maximum;
                if (kind == 0) {
                    if (!alpha.empty() && sample == alpha[1]) color[3] = 0;
                    color[0] = color[1] = color[2] = static_cast<uint8_t>(sample * 255 / maximum);
                } else {
                    if (sample * 3 + 2 >= table.size()) return {};
                    for (size_t k = 0; k < 3; ++k) color[k] = table[sample * 3 + k];
                    if (sample < alpha.size()) color[3] = alpha[sample];
                }
            } else {
                const uint8_t* pixel = line + x * channels;
                for (int k = 0; k < 3; ++k) color[k] = channels >= 3 ? pixel[k] : pixel[0];
                if (channels == 2 || channels == 4) color[3] = pixel[channels - 1];
            }
            std::memcpy(picture.rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4, color, 4);
        }
        before.assign(line, line + stride);
    }
    return picture;
}

std::string encodeBase64(const std::vector<uint8_t>& bytes) {
    static const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t k = 0; k < bytes.size(); k += 3) {
        uint32_t group = static_cast<uint32_t>(bytes[k]) << 16;
        if (k + 1 < bytes.size()) group |= static_cast<uint32_t>(bytes[k + 1]) << 8;
        if (k + 2 < bytes.size()) group |= bytes[k + 2];
        out += kDigits[(group >> 18) & 0x3F];
        out += kDigits[(group >> 12) & 0x3F];
        out += k + 1 < bytes.size() ? kDigits[(group >> 6) & 0x3F] : '=';
        out += k + 2 < bytes.size() ? kDigits[group & 0x3F] : '=';
    }
    return out;
}

} // namespace image
} // namespace smas
