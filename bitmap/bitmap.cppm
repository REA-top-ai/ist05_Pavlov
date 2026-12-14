module;

#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

export module bitmap.image;
export import bitmap.histogram;

export namespace bmp {

struct Pixel {
    unsigned red;
    unsigned green;
    unsigned blue;

    double luminance() const
    {
        return (2126U * red + 7152U * green + 722U * blue) / 10000.0;
    }
};

struct Analysis {
    std::uint64_t width;
    std::uint64_t height;
    unsigned depth;
    std::array<Pixel, 4> corners;
    Histogram histogram;
};

Analysis analyze(const char* path);

}

namespace bmp {

namespace {

constexpr std::uint32_t uncompressed = 0;
constexpr std::uint32_t bitfields = 3;
constexpr std::uint64_t headerSize = 54;

std::uint32_t littleEndian(std::span<const unsigned char> bytes)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        value |= std::uint32_t{bytes[i]} << (8 * i);
    }
    return value;
}

void readAt(std::ifstream& file, std::uint64_t offset, std::span<unsigned char> bytes)
{
    file.seekg(static_cast<std::streamoff>(offset));
    if (!file.read(reinterpret_cast<char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("Could not read the BMP file at offset " + std::to_string(offset));
    }
}

struct ColorChannel {
    std::uint32_t mask;
    unsigned shift;
    std::uint32_t maxValue;

    explicit ColorChannel(std::uint32_t channelMask)
        : mask(channelMask),
          shift(static_cast<unsigned>(std::countr_zero(channelMask))),
          maxValue(channelMask == 0 ? 0 : channelMask >> shift)
    {
        if (maxValue == 0 || (maxValue & (maxValue + 1U)) != 0) {
            throw std::runtime_error("Invalid BMP color mask");
        }
    }

    unsigned read(std::uint32_t pixel) const
    {
        const auto value = (pixel & mask) >> shift;
        return static_cast<unsigned>((std::uint64_t{value} * 255 + maxValue / 2) / maxValue);
    }
};

std::array<ColorChannel, 3> readChannels(
    std::ifstream& file, unsigned depth, std::uint32_t compression, std::uint64_t pixelOffset)
{
    std::array<std::uint32_t, 3> masks{0x00ff0000, 0x0000ff00, 0x000000ff};
    if (compression == bitfields) {
        std::array<unsigned char, 12> maskBytes{};
        if (pixelOffset < headerSize + maskBytes.size()) {
            throw std::runtime_error("BMP pixel data overlaps the color masks");
        }
        readAt(file, headerSize, maskBytes);
        const auto bytes = std::span{maskBytes};
        masks = {littleEndian(bytes.first<4>()), littleEndian(bytes.subspan<4, 4>()),
                 littleEndian(bytes.last<4>())};
    } else if (depth == 16) {
        masks = {0x7c00, 0x03e0, 0x001f};
    }

    const auto [red, green, blue] = masks;
    if ((red & green) || (red & blue) || (green & blue)
        || (depth == 16 && (red | green | blue) > 0xffff)) {
        throw std::runtime_error("BMP color masks overlap or exceed the pixel size");
    }
    return {ColorChannel(red), ColorChannel(green), ColorChannel(blue)};
}

Pixel decodePixel(std::span<const unsigned char> bytes, const std::array<ColorChannel, 3>& channels)
{
    const auto value = littleEndian(bytes);
    return {channels[0].read(value), channels[1].read(value), channels[2].read(value)};
}

Pixel readPixel(std::ifstream& file, std::uint64_t offset, unsigned pixelSize,
                const std::array<ColorChannel, 3>& channels)
{
    std::array<unsigned char, 4> bytes{};
    auto encoded = std::span{bytes}.first(pixelSize);
    readAt(file, offset, encoded);
    return decodePixel(encoded, channels);
}

}

Analysis analyze(const char* path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("Could not open the BMP file");
    }
    const auto end = file.tellg();
    if (end < static_cast<std::streamoff>(headerSize)) {
        throw std::runtime_error("Incomplete BMP header");
    }
    const auto fileSize = static_cast<std::uint64_t>(end);

    std::array<unsigned char, headerSize> header{};
    readAt(file, 0, header);
    const auto bytes = std::span{header};
    if (bytes[0] != 'B' || bytes[1] != 'M') {
        throw std::runtime_error("The file does not have a BMP signature");
    }

    const std::uint64_t pixelOffset = littleEndian(bytes.subspan<10, 4>());
    const std::uint64_t dibSize = littleEndian(bytes.subspan<14, 4>());
    const auto signedWidth = std::bit_cast<std::int32_t>(littleEndian(bytes.subspan<18, 4>()));
    const auto signedHeight = std::bit_cast<std::int32_t>(littleEndian(bytes.subspan<22, 4>()));
    const auto planes = littleEndian(bytes.subspan<26, 2>());
    const auto depth = littleEndian(bytes.subspan<28, 2>());
    const auto compression = littleEndian(bytes.subspan<30, 4>());

    if (dibSize < 40 || pixelOffset < 14 + dibSize || pixelOffset > fileSize
        || signedWidth <= 0 || signedHeight == 0 || planes != 1) {
        throw std::runtime_error("Invalid or unsupported BMP header");
    }
    if ((depth != 16 && depth != 24 && depth != 32)
        || (compression != uncompressed && (compression != bitfields || depth == 24))) {
        throw std::runtime_error("Only 16-, 24- and 32-bit BMP files with BI_RGB or BI_BITFIELDS are supported");
    }

    const bool topDown = signedHeight < 0;
    const auto width = static_cast<std::uint64_t>(signedWidth);
    const auto height = static_cast<std::uint64_t>(
        topDown ? -static_cast<std::int64_t>(signedHeight) : signedHeight);
    const auto pixelSize = depth / 8;
    const auto rowSize = (width * pixelSize + 3) & ~std::uint64_t{3};
    if (height > (fileSize - pixelOffset) / rowSize) {
        throw std::runtime_error("Incomplete BMP pixel data");
    }
    if (!std::in_range<std::size_t>(rowSize)) {
        throw std::runtime_error("BMP row is too large for this platform");
    }

    const auto channels = readChannels(file, depth, compression, pixelOffset);
    const auto top = pixelOffset + (topDown ? 0 : (height - 1) * rowSize);
    const auto bottom = pixelOffset + (topDown ? (height - 1) * rowSize : 0);
    const auto right = (width - 1) * pixelSize;
    Analysis result{
        width,
        height,
        depth,
        {readPixel(file, top, pixelSize, channels),
         readPixel(file, top + right, pixelSize, channels),
         readPixel(file, bottom, pixelSize, channels),
         readPixel(file, bottom + right, pixelSize, channels)},
        {},
    };

    std::vector<unsigned char> row(static_cast<std::size_t>(rowSize));
    const auto dataBytes = static_cast<std::size_t>(width * pixelSize);
    file.seekg(static_cast<std::streamoff>(pixelOffset));
    for (std::uint64_t y = 0; y < height; ++y) {
        if (!file.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row.size()))) {
            throw std::runtime_error("Could not read the BMP pixel rows");
        }
        for (std::size_t x = 0; x < dataBytes; x += pixelSize) {
            const auto pixel = decodePixel(std::span{row}.subspan(x, pixelSize), channels);
            result.histogram.add({static_cast<double>(pixel.red), static_cast<double>(pixel.green),
                                  static_cast<double>(pixel.blue), pixel.luminance()});
        }
    }
    return result;
}

}
