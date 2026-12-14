#include <array>
#include <iomanip>
#include <iostream>

import bitmap.image;

int main(int argc, char* argv[]) try
{
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <image.bmp>\n";
        return 1;
    }

    const auto image = bmp::analyze(argv[1]);
    std::cout << "Width: " << image.width << "\nHeight: " << image.height
              << "\nDepth: " << image.depth << " bits\n";
    std::cout << std::fixed << std::setprecision(3);

    constexpr std::array corners{"Top left", "Top right", "Bottom left", "Bottom right"};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto& pixel = image.corners[i];
        std::cout << corners[i] << ": R=" << pixel.red << " G=" << pixel.green
                  << " B=" << pixel.blue << " Y=" << pixel.luminance() << '\n';
    }

    constexpr std::array labels{"R", "G", "B", "Y"};
    constexpr std::array channels{bmp::Channel::red, bmp::Channel::green,
                                  bmp::Channel::blue, bmp::Channel::luminance};
    constexpr auto binCount = bmp::Histogram::binCount;
    constexpr auto groupCount = bmp::Histogram::groupCount;
    for (std::size_t channel = 0; channel < channels.size(); ++channel) {
        const auto groups = image.histogram.groups(channels[channel]);
        std::cout << "Histogram " << labels[channel] << ':';
        for (std::size_t group = 0; group < groups.size(); ++group) {
            const auto first = (group * binCount + groupCount - 1) / groupCount;
            const auto last = ((group + 1) * binCount + groupCount - 1) / groupCount - 1;
            std::cout << ' ' << first << '-' << last << '=' << groups[group];
        }
        std::cout << '\n';
    }
    std::cout << "Means:";
    for (std::size_t i = 0; i < channels.size(); ++i) {
        std::cout << ' ' << labels[i] << '=' << image.histogram.mean(channels[i]);
    }
    std::cout << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Error: " << error.what() << '\n';
    return 1;
}
