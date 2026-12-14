#include "indexed_list.h"

#include <iostream>

int main(int argc, char* argv[]) try
{
    if (argc != 2) {
        std::cerr << "Usage: deduplicate_list <list.bin>\n";
        return 1;
    }
    const auto path = std::filesystem::canonical(argv[1]);
    const indexed_list::LinkedList list(path);
    const indexed_list::Index index(list);
    const auto before = list.values();
    const auto after = index.values();
    if (before != after) {
        indexed_list::writeNumbers(path, after);
    }
    std::cout << "List saved in ascending order. Entries: " << before.size() << " -> " << after.size() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Error: " << error.what() << '\n';
    return 1;
}
