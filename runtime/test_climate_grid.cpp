#include "climate_grid.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes read_fixture(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() != static_cast<std::streamoff>(pywel::climate_dds_bytes)) {
        throw std::runtime_error("missing or wrong-sized DDS fixture");
    }
    Bytes bytes(pywel::climate_dds_bytes);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("incomplete DDS fixture");
    }
    return bytes;
}

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_fixture(const Bytes& dds)
{
    auto grid = pywel::decode_climate_grid(dds);
    require(grid && grid->size() == pywel::climate_texels, "valid fixture refused");
    for (std::size_t index = 0; index < grid->size(); ++index) {
        const std::size_t row = index / pywel::climate_side;
        const std::size_t column = index % pywel::climate_side;
        const std::size_t offset = 128 + ((511 - row) * 512 + column) * 4;
        auto word = (*grid)[index];
        for (std::size_t channel = 4; channel != 0; --channel, word >>= 8) {
            require((word & 255) == dds[offset + channel - 1], "wrong row or channel order");
        }
    }

    require(!pywel::decode_climate_grid({}), "empty data accepted");
    require(!pywel::decode_climate_grid(std::span(dds).first(dds.size() - 1)), "truncation accepted");
    constexpr std::size_t invalid_offsets[]{12, 28, 32, 84, 92, 112};
    for (const auto offset : invalid_offsets) {
        auto altered = dds;
        altered[offset] ^= 1;
        require(!pywel::decode_climate_grid(altered), "malformed header accepted");
    }
}

}  // namespace

int main(int argc, char** argv)
try {
    if (argc != 3) {
        std::cerr << "usage: test_climate_grid <baseline.dds> <winter.dds>\n";
        return 2;
    }
    check_fixture(read_fixture(argv[1]));
    check_fixture(read_fixture(argv[2]));
    std::cout << "Verified 524288 native-layout words and 16 malformed-input checks\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
