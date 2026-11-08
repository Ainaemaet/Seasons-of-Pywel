#include "bootstrap_windows.hpp"

#include <iostream>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 5) {
        std::cerr << "usage: test_bootstrap <real image> <short image> <same-size wrong image> <missing image>\n";
        return 2;
    }
    using pywel::HostStatus;
    struct Case {
        std::filesystem::path image;
        HostStatus expected;
    };
    const Case cases[]{
        {argv[1], HostStatus::matching_disk_profile},
        {argv[2], HostStatus::wrong_size},
        {argv[3], HostStatus::different_profile},
        {argv[4], HostStatus::unreadable},
        {L"unrelated.exe", HostStatus::other_process},
    };
    for (const auto& test : cases) {
        const auto actual = pywel::inspect_game_file(test.image);
        if (actual != test.expected) {
            std::cerr << "Expected " << pywel::describe_host(test.expected)
                      << ", got " << pywel::describe_host(actual) << '\n';
            return 1;
        }
    }
    std::cout << "Windows host bootstrap verified: admitted profile and four refusal paths\n";
}
