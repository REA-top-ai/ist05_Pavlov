#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace indexed_list {

using Number = std::int32_t;

Number parseNumber(std::string_view text);
void writeNumbers(const std::filesystem::path& path, std::span<const Number> values);

class LinkedList {
public:
    LinkedList() = default;
    explicit LinkedList(const std::filesystem::path& path);
    ~LinkedList();

    void append(Number value);
    std::vector<Number> values() const;

private:
    struct Node {
        Number value;
        std::unique_ptr<Node> next;
        Node* previous = nullptr;
    };

    std::unique_ptr<Node> head_;
    Node* tail_ = nullptr;
};

struct SearchResult {
    std::optional<Number> exact;
    std::optional<Number> lower;
    std::optional<Number> higher;
};

enum class IndexFileFormat { practice, legacy };

class Index {
public:
    explicit Index(const LinkedList& list);
    Index(const std::filesystem::path& path, const LinkedList& list, IndexFileFormat format);

    std::vector<Number> values() const;
    std::size_t save(const std::filesystem::path& path) const;
    SearchResult search(Number target) const;

private:
    struct Node {
        Number value;
        std::unique_ptr<Node> left;
        std::unique_ptr<Node> right;
    };

    explicit Index(std::vector<Number> orderedValues);
    static std::unique_ptr<Node> buildTree(std::span<const Number> orderedValues);
    static void collectValues(const Node* node, std::vector<Number>& values);

    std::unique_ptr<Node> root_;
};

}
