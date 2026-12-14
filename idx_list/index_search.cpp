#include "indexed_list.h"

#include <iostream>

int main(int argc, char* argv[]) try
{
    const bool legacy = argc == 5 && std::string_view(argv[4]) == "--legacy-index";
    if (argc != 4 && !legacy) {
        std::cerr << "Usage: index_search <list.bin> <index.bin> <number> [--legacy-index]\n";
        return 1;
    }
    const auto target = indexed_list::parseNumber(argv[3]);
    const indexed_list::LinkedList list(argv[1]);
    const auto format = legacy ? indexed_list::IndexFileFormat::legacy
                               : indexed_list::IndexFileFormat::practice;
    const indexed_list::Index index(argv[2], list, format);

    const auto result = index.search(target);
    if (result.exact) {
        std::cout << "Exact match: " << *result.exact << '\n';
        return 0;
    }
    std::cout << "No exact match for " << target << '\n';
    if (result.lower) {
        std::cout << "Nearest lower value: " << *result.lower << '\n';
    }
    if (result.higher) {
        std::cout << "Nearest higher value: " << *result.higher << '\n';
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Error: " << error.what() << '\n';
    return 1;
}
