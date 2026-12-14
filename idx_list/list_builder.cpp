#include "indexed_list.h"

#include <iostream>

int main(int argc, char* argv[]) try
{
    if (argc < 3) {
        std::cerr << "Usage: list_builder <list.bin> <number1> [number2 ...]\n";
        return 1;
    }
    indexed_list::LinkedList list;
    for (int i = 2; i < argc; ++i) {
        list.append(indexed_list::parseNumber(argv[i]));
    }
    indexed_list::writeNumbers(argv[1], list.values());
    std::cout << "Saved " << argc - 2 << " integers to " << argv[1] << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Error: " << error.what() << '\n';
    return 1;
}
