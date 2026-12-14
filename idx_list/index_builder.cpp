#include "indexed_list.h"

#include <iostream>
#include <stdexcept>

int main(int argc, char* argv[]) try
{
    if (argc != 3) {
        std::cerr << "Usage: index_builder <list.bin> <index.bin>\n";
        return 1;
    }
    const std::filesystem::path listPath(argv[1]);
    const std::filesystem::path indexPath(argv[2]);
    const indexed_list::LinkedList list(listPath);
    if (std::filesystem::exists(indexPath) && std::filesystem::equivalent(listPath, indexPath)) {
        throw std::invalid_argument("The list and index must be different files");
    }
    const indexed_list::Index index(list);
    const auto count = index.save(indexPath);
    std::cout << "Saved an index of " << count << " unique integers to " << indexPath << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Error: " << error.what() << '\n';
    return 1;
}
