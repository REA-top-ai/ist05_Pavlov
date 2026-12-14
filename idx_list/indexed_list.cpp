#include "indexed_list.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace indexed_list {
namespace {

namespace fs = std::filesystem;

class TemporaryOutput {
public:
    explicit TemporaryOutput(const fs::path& destination)
    {
        const auto directory = destination.has_parent_path() ? destination.parent_path() : fs::path(".");
        std::random_device random;
        for (int attempt = 0; attempt < 16; ++attempt) {
            const auto candidate = directory / (".idx-list-" + std::to_string(random()));
            if (fs::create_directory(candidate)) {
                directory_ = candidate;
                return;
            }
        }
        throw std::runtime_error("Could not create a temporary output directory");
    }

    TemporaryOutput(const TemporaryOutput&) = delete;
    TemporaryOutput& operator=(const TemporaryOutput&) = delete;

    ~TemporaryOutput()
    {
        std::error_code error;
        fs::remove(directory_ / "data.bin", error);
        fs::remove(directory_, error);
    }

    fs::path path() const
    {
        return directory_ / "data.bin";
    }

private:
    fs::path directory_;
};

constexpr std::size_t numberSize = 4;

std::vector<Number> readNumbers(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not open " + path.string());
    }
    std::vector<Number> values;
    std::array<unsigned char, numberSize> bytes{};
    while (file.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
        std::uint32_t encoded = 0;
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            encoded |= std::uint32_t{bytes[i]} << (8 * i);
        }
        values.push_back(std::bit_cast<Number>(encoded));
    }
    if (file.bad() || !file.eof() || file.gcount() != 0) {
        throw std::runtime_error("Could not read complete 32-bit integers from " + path.string());
    }
    return values;
}

std::vector<Number> sortedUnique(std::vector<Number> values)
{
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

std::vector<Number> readIndex(const fs::path& path, const LinkedList& list, IndexFileFormat format)
{
    const auto stored = readNumbers(path);
    std::span<const Number> payload = stored;
    if (format == IndexFileFormat::practice) {
        if (stored.empty() || !std::cmp_equal(stored.front(), stored.size() - 1)) {
            throw std::runtime_error("Invalid index count. Rebuild the index.");
        }
        payload = payload.subspan(1);
    }
    auto expected = sortedUnique(list.values());
    if (!std::ranges::equal(payload, expected)) {
        throw std::runtime_error("The index does not match the list. Rebuild the index.");
    }
    return expected;
}

}

Number parseNumber(std::string_view text)
{
    const auto original = text;
    if (text.starts_with('+')) {
        text.remove_prefix(1);
        if (text.starts_with('-')) {
            throw std::invalid_argument("Invalid 32-bit integer: " + std::string(original));
        }
    }
    Number value{};
    const auto end = text.data() + text.size();
    const auto [position, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc{} || position != end) {
        throw std::invalid_argument("Invalid 32-bit integer: " + std::string(original));
    }
    return value;
}

void writeNumbers(const fs::path& path, std::span<const Number> values)
{
    // Publish the file only after all of its contents have been written.
    const TemporaryOutput temporary(path);
    const auto temporaryPath = temporary.path();
    std::ofstream file(temporaryPath, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Could not create output for " + path.string());
    }
    for (const auto value : values) {
        const auto encoded = std::bit_cast<std::uint32_t>(value);
        std::array<unsigned char, numberSize> bytes{};
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            bytes[i] = static_cast<unsigned char>((encoded >> (8 * i)) & 0xffU);
        }
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    file.close();
    if (!file) {
        throw std::runtime_error("Could not write " + path.string());
    }
    fs::rename(temporaryPath, path);
}

LinkedList::LinkedList(const fs::path& path) : LinkedList()
{
    for (const auto value : readNumbers(path)) {
        append(value);
    }
}

LinkedList::~LinkedList()
{
    while (tail_) {
        auto* previous = tail_->previous;
        if (previous) {
            previous->next.reset();
        } else {
            head_.reset();
        }
        tail_ = previous;
    }
}

void LinkedList::append(Number value)
{
    auto node = std::make_unique<Node>(Node{value, nullptr, tail_});
    auto* newTail = node.get();
    if (tail_) {
        tail_->next = std::move(node);
    } else {
        head_ = std::move(node);
    }
    tail_ = newTail;
}

std::vector<Number> LinkedList::values() const
{
    std::vector<Number> result;
    for (const auto* node = head_.get(); node; node = node->next.get()) {
        result.push_back(node->value);
    }
    return result;
}

Index::Index(const LinkedList& list) : Index(sortedUnique(list.values()))
{
}

Index::Index(const fs::path& path, const LinkedList& list, IndexFileFormat format)
    : Index(readIndex(path, list, format))
{
}

Index::Index(std::vector<Number> orderedValues) : root_(buildTree(orderedValues))
{
}

std::unique_ptr<Index::Node> Index::buildTree(std::span<const Number> orderedValues)
{
    if (orderedValues.empty()) {
        return nullptr;
    }
    const auto middle = orderedValues.size() / 2;
    return std::make_unique<Node>(Node{
        orderedValues[middle],
        buildTree(orderedValues.first(middle)),
        buildTree(orderedValues.subspan(middle + 1)),
    });
}

void Index::collectValues(const Node* node, std::vector<Number>& values)
{
    if (node) {
        collectValues(node->left.get(), values);
        values.push_back(node->value);
        collectValues(node->right.get(), values);
    }
}

std::vector<Number> Index::values() const
{
    std::vector<Number> result;
    collectValues(root_.get(), result);
    return result;
}

std::size_t Index::save(const fs::path& path) const
{
    auto payload = values();
    const auto count = payload.size();
    if (count == 0) {
        throw std::invalid_argument("Cannot build an index from an empty list");
    }
    if (count > static_cast<std::size_t>(std::numeric_limits<Number>::max())) {
        throw std::length_error("Too many values for the index file format");
    }
    payload.insert(payload.begin(), static_cast<Number>(count));
    writeNumbers(path, payload);
    return count;
}

SearchResult Index::search(Number target) const
{
    SearchResult result;
    for (const auto* node = root_.get(); node;) {
        if (target == node->value) {
            result.exact = node->value;
            return result;
        }
        if (target < node->value) {
            result.higher = node->value;
            node = node->left.get();
        } else {
            result.lower = node->value;
            node = node->right.get();
        }
    }
    return result;
}

}
