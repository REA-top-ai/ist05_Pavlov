module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

export module bitmap.histogram;

export namespace bmp {

enum class Channel : std::size_t { red, green, blue, luminance };

class Histogram {
public:
    static constexpr std::size_t binCount = 256;
    static constexpr std::size_t groupCount = 10;

    void add(const std::array<double, 4>& values)
    {
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto bin = static_cast<std::size_t>(std::clamp(values[i], 0.0, 255.0));
            ++bins_[i][bin];
            totals_[i] += values[i];
        }
        ++pixels_;
    }

    std::array<std::uint64_t, groupCount> groups(Channel channel) const
    {
        std::array<std::uint64_t, groupCount> result{};
        const auto& bins = bins_[static_cast<std::size_t>(channel)];
        for (std::size_t level = 0; level < bins.size(); ++level) {
            result[level * groupCount / binCount] += bins[level];
        }
        return result;
    }

    double mean(Channel channel) const
    {
        const auto total = totals_[static_cast<std::size_t>(channel)];
        return pixels_ == 0 ? 0.0 : static_cast<double>(total / static_cast<long double>(pixels_));
    }

private:
    std::array<std::array<std::uint64_t, binCount>, 4> bins_{};
    std::array<long double, 4> totals_{};
    std::uint64_t pixels_ = 0;
};

}
