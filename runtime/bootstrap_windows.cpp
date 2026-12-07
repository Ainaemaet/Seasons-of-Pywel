#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include "calendar_profile_windows.hpp"
#include "water_profile_windows.hpp"

#ifdef PYWEL_WATER_MEMBERSHIP_DIAGNOSTIC
#include "water_membership_capture_windows.hpp"
#include "water_selected_actor_capture_windows.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwchar>
#include <fstream>
#include <limits>
#include <span>

namespace pywel {
namespace {

struct DiskWindow {
    std::streamoff offset;
    unsigned long bytes;
    std::uint32_t rva = 0;
};

constexpr std::streamoff image_size = 326872984;
constexpr std::array disk_windows{
    DiskWindow{0, 1024},
    DiskWindow{0x5ef8a68, 30},
    DiskWindow{0x28ce780, 1686},
    DiskWindow{0x40c3120, 548},
    DiskWindow{0xd91a5a0, 338},
    DiskWindow{0x3aca8f1, 28},
    DiskWindow{0x10a206c9, 28},
    // Texture-reference dispatch, readiness and resource acquisition.
    DiskWindow{0x5ff3ed0, 48},
    DiskWindow{0x36507d0, 33},
    DiskWindow{0x3650800, 1221},
    // Named manager dispatch, reader and retained-resource release.
    DiskWindow{0x3a4a902, 23},
    DiskWindow{0x3a4ac4a, 7},
    DiskWindow{0x6098080, 8},
    DiskWindow{0x3a4c529, 5},
    DiskWindow{0x3a4ec70, 532},
    DiskWindow{0x3d73a0, 92},
    // Shared client field owner, clock path, and select/clear boundaries.
    DiskWindow{0xbdb605, 8},
    DiskWindow{0xa2c780, 82},
    DiskWindow{0xa2cf01, 61},
    DiskWindow{0xa2d0c0, 7},
    DiskWindow{0xa2d1e6, 7},
    DiskWindow{0xa2d29a, 7},
    DiskWindow{0xbdc692, 12},
    DiskWindow{0xbdc945, 15},
    DiskWindow{0xbdca39, 7},
    DiskWindow{0xbdf3ad, 66},
    DiskWindow{0x22a8fb0, 282},
    DiskWindow{0x594cfa0, 8},
    DiskWindow{0xaaa8a0, 14},
    DiskWindow{0xaaa221, 22},
    DiskWindow{0xaaa650, 5},
    DiskWindow{0x93236d1, 23},
    DiskWindow{0x24814c0, 193},
    DiskWindow{0xbdb818, 15},
    DiskWindow{0xa2e8a1, 12},
    DiskWindow{0xb3fcf9, 36},
    DiskWindow{0x8554f3, 28},
    // Ordinary and alternate completion stores, at PE file offsets.
    DiskWindow{0x8559ed, 8},
    DiskWindow{0x858b54, 7},
};
using DiskDigest = std::array<std::uint8_t, 32>;
constexpr DiskDigest disk_profile{
    0x68, 0xed, 0xf7, 0x21, 0x7c, 0xfd, 0x0c, 0x1a, 0x69, 0x4c, 0x8b, 0x83, 0x29, 0x79, 0xae, 0x4b,
    0xd6, 0x73, 0xad, 0x1c, 0x87, 0xd9, 0xde, 0x0a, 0x62, 0x0e, 0x57, 0x7b, 0xf0, 0x17, 0x83, 0x27,
};

// The pinned PE strips relocations. Each capture window records its raw
// offset and its mapped RVA. The first entry is the shared PE header.
constexpr std::uint64_t pinned_image_base = 0x140000000;
constexpr std::uint32_t pinned_image_size = 0x13cc4000;
constexpr std::array climate_image_windows{
    DiskWindow{0x0, 1024, 0x0},
    DiskWindow{0x2f01b31, 58, 0x2f02731},
    DiskWindow{0x2f01ba4, 11, 0x2f027a4},
    DiskWindow{0x31712e0, 134, 0x3171ee0},
    DiskWindow{0x33b9480, 40, 0x33ba080},
    DiskWindow{0x33b9564, 32, 0x33ba164},
    DiskWindow{0x33bbde0, 5, 0x33bc9e0},
    DiskWindow{0x33bcae5, 32, 0x33bd6e5},
    DiskWindow{0x33bcc2d, 46, 0x33bd82d},
    DiskWindow{0x33bcd47, 70, 0x33bd947},
    DiskWindow{0x33bce01, 33, 0x33bda01},
    DiskWindow{0x3b741c0, 29, 0x3b74dc0},
    DiskWindow{0x3b75be6, 40, 0x3b767e6},
    DiskWindow{0x3b75d54, 89, 0x3b76954},
    DiskWindow{0x3b76117, 26, 0x3b76d17},
    DiskWindow{0x3b7ea11, 35, 0x3b7f611},
    DiskWindow{0x3b7ea73, 40, 0x3b7f673},
    DiskWindow{0x3b7eae6, 60, 0x3b7f6e6},
    DiskWindow{0x3b7f6d0, 48, 0x3b802d0},
    DiskWindow{0x3b7f866, 51, 0x3b80466},
    DiskWindow{0x3b7f9d8, 30, 0x3b805d8},
    DiskWindow{0x3b7fa58, 107, 0x3b80658},
    DiskWindow{0x3b7faee, 53, 0x3b806ee},
    DiskWindow{0x3b7fb50, 48, 0x3b80750},
    DiskWindow{0x3b7fb80, 95, 0x3b80780},
    DiskWindow{0x3b7fc12, 71, 0x3b80812},
    DiskWindow{0x3b7fc70, 94, 0x3b80870},
    DiskWindow{0x3b7fd10, 100, 0x3b80910},
    DiskWindow{0x3b7fdc0, 5, 0x3b809c0},
    DiskWindow{0x3b7ffc0, 88, 0x3b80bc0},
    DiskWindow{0x3b80020, 77, 0x3b80c20},
    DiskWindow{0x3b80084, 20, 0x3b80c84},
    DiskWindow{0x3b8021c, 15, 0x3b80e1c},
    DiskWindow{0x3b802cf, 46, 0x3b80ecf},
    DiskWindow{0x3b808f0, 56, 0x3b814f0},
    DiskWindow{0x3ba38dc, 7, 0x3ba44dc},
    DiskWindow{0x3ba3964, 34, 0x3ba4564},
    DiskWindow{0x3ba39e8, 55, 0x3ba45e8},
    DiskWindow{0x3ba3ad0, 7, 0x3ba46d0},
    DiskWindow{0x3ba3b5a, 155, 0x3ba475a},
    DiskWindow{0x3ba3c20, 275, 0x3ba4820},
    DiskWindow{0x3ba5812, 35, 0x3ba6412},
    DiskWindow{0x3bab534, 70, 0x3bac134},
    DiskWindow{0x3bb68f8, 49, 0x3bb74f8},
    DiskWindow{0x3bb7a80, 263, 0x3bb8680},
    DiskWindow{0x3bc79b4, 4, 0x3bc85b4},
    DiskWindow{0x3c04de2, 84, 0x3c059e2},
    DiskWindow{0x3c06920, 46, 0x3c07520},
    DiskWindow{0x3c0694e, 17, 0x3c0754e},
    DiskWindow{0x3c06ab0, 67, 0x3c076b0},
    DiskWindow{0x3c06ce5, 47, 0x3c078e5},
    DiskWindow{0x3c06d2d, 94, 0x3c0792d},
    DiskWindow{0x3c06eb0, 40, 0x3c07ab0},
    DiskWindow{0x3c06ee4, 41, 0x3c07ae4},
    DiskWindow{0x3c072ef, 12, 0x3c07eef},
    DiskWindow{0x3c07317, 4, 0x3c07f17},
    DiskWindow{0x40f4790, 5, 0x40f5390},
    DiskWindow{0x40f48b0, 5, 0x40f54b0},
    DiskWindow{0x4100723, 10, 0x4101323},
    DiskWindow{0x410f51e, 104, 0x411011e},
    DiskWindow{0x4144230, 98, 0x4144e30},
    DiskWindow{0x4144751, 56, 0x4145351},
    DiskWindow{0x41447eb, 12, 0x41453eb},
    DiskWindow{0x416aaa0, 98, 0x416b6a0},
    DiskWindow{0x416b77c, 22, 0x416c37c},
    DiskWindow{0x416b9fd, 56, 0x416c5fd},
    DiskWindow{0x416ba4b, 26, 0x416c64b},
    DiskWindow{0x5f82c30, 64, 0x5f83830},
    DiskWindow{0x60bd5e8, 24, 0x60be1e8},
    DiskWindow{0x60bdc48, 8, 0x60be848},
    DiskWindow{0x60bdd10, 64, 0x60be910},
    DiskWindow{0x60bdd50, 16, 0x60be950},
    DiskWindow{0x60bdd60, 56, 0x60be960},
    DiskWindow{0x60be5b8, 64, 0x60bf1b8},
    DiskWindow{0x6122378, 16, 0x6122f78},
    DiskWindow{0x61223a8, 112, 0x6122fa8},
    DiskWindow{0x6130ee0, 8, 0x6131ae0},
    DiskWindow{0x61320a8, 8, 0x6132ca8},
    DiskWindow{0x61320b8, 8, 0x6132cb8},
    DiskWindow{0x6132138, 8, 0x6132d38},
    DiskWindow{0xa7f31fc, 4, 0xad003fc},
    DiskWindow{0xf3dab00, 49, 0xf8e7d00},
    DiskWindow{0xf3dac9b, 7, 0xf8e7e9b},
    DiskWindow{0xf3dad8c, 7, 0xf8e7f8c},
    DiskWindow{0xf3dade5, 102, 0xf8e7fe5},
    DiskWindow{0xf974cc8, 4, 0xfe81ec8},
    DiskWindow{0x10b0bba0, 535, 0x11018da0},
    DiskWindow{0x1146f2c8, 4, 0x1197c4c8},
    DiskWindow{0x115ffeae, 51, 0x11b0d0ae},
    DiskWindow{0x11600900, 31, 0x11b0db00},
    DiskWindow{0x11600987, 129, 0x11b0db87},
    DiskWindow{0x116073ad, 10, 0x11b145ad},
    DiskWindow{0x11607ef8, 24, 0x11b150f8},
    DiskWindow{0x11613074, 18, 0x11b20274},
};
static_assert(std::ranges::all_of(climate_image_windows, [](const DiskWindow& window) {
    return window.rva < pinned_image_size && window.bytes <= pinned_image_size - window.rva;
}));
constexpr auto climate_capture_windows = std::span(climate_image_windows).subspan<1>();
constexpr auto loaded_header_window = std::span(climate_image_windows).first<1>();
constexpr DiskDigest loaded_header_profile{
    0x92, 0x05, 0xae, 0xb4, 0xcc, 0x85, 0x33, 0x0b, 0x7a, 0xa7, 0xf9, 0x26, 0x8c, 0xeb, 0xcb, 0x6d,
    0x23, 0x8d, 0x74, 0xb2, 0x98, 0x02, 0x61, 0x9d, 0x33, 0x40, 0xdd, 0x55, 0xcb, 0xc5, 0x8e, 0xc3,
};
constexpr DiskDigest climate_capture_profile{
    0xe3, 0xd2, 0xc4, 0xeb, 0x2f, 0x94, 0x8a, 0x18, 0xac, 0xa1, 0xa8, 0xc2, 0xd1, 0x7d, 0xcd, 0xe2,
    0x4f, 0x80, 0x3c, 0x1b, 0x4e, 0xe4, 0x4c, 0x6a, 0x9d, 0x2c, 0x43, 0xe8, 0xd4, 0xa8, 0xc5, 0x60,
};

// Separate scope for the field observer and its native stack witnesses.
constexpr std::array field_capture_windows{
    DiskWindow{0xbdefd0, 35, 0xbdfbd0},  // outer frame prologue
    DiskWindow{0xbdf3ad, 75, 0xbdffad},  // outer calls and returns
    DiskWindow{0x855050, 54, 0x855c50},  // transition prologue
    DiskWindow{0x85514e, 26, 0x855d4e},  // transition phase dispatch
    DiskWindow{0x855a80, 92, 0x856680},  // transition dispatch table
    DiskWindow{0x855463, 11, 0x856063},  // transition to clear
    DiskWindow{0x8554f3, 11, 0x8560f3},  // transition to select
    DiskWindow{0x85598d, 111, 0x85658d},  // ordinary completion
    DiskWindow{0x8565c0, 42, 0x8571c0},  // select helper
    DiskWindow{0x856646, 8, 0x857246},  // select helper call
    DiskWindow{0xaaa0e0, 43, 0xaaace0},  // select prologue
    DiskWindow{0xaaa228, 23, 0xaaae28},  // select store
    DiskWindow{0x856170, 40, 0x856d70},  // clear helper
    DiskWindow{0x856514, 8, 0x857114},  // clear helper call
    DiskWindow{0xaaa650, 5, 0xaab250},  // clear entry jump
    DiskWindow{0x93235c0, 27, 0x98307c0},  // clear prologue
    DiskWindow{0x93236d1, 30, 0x98308d1},  // clear store
    DiskWindow{0x858b30, 43, 0x859730},  // alternate store
    DiskWindow{0x914542a, 23, 0x965262a},  // alternate caller
    DiskWindow{0xa2e860, 84, 0xa2f460},  // owner update clock call
    DiskWindow{0xb3fcd0, 80, 0xb408d0},  // clock producer
    DiskWindow{0x22a8fb0, 73, 0x22a9bb0},  // clock getter
    DiskWindow{0x594cfa0, 8, 0x594dba0},  // client field index virtual
    DiskWindow{0xaaa8a0, 14, 0xaab4a0},  // client field index reader
    DiskWindow{0x5551e0, 56, 0x555de0},  // registry entry lookup
};
static_assert(std::ranges::all_of(field_capture_windows, [](const DiskWindow& window) {
    return window.rva < pinned_image_size && window.bytes <= pinned_image_size - window.rva;
}));
constexpr DiskDigest field_capture_profile{
    0x9a, 0x6f, 0x40, 0xac, 0xc8, 0x41, 0x5e, 0x6b, 0xbb, 0xe2, 0x1d, 0x6a, 0x82, 0xb3, 0x7c, 0x20,
    0x17, 0x54, 0xee, 0x02, 0x1e, 0xc3, 0x4b, 0x72, 0x9c, 0x5f, 0x1e, 0x82, 0x8a, 0x9f, 0x3f, 0xfa,
};

// The disk evidence bounds these routes. A match does not authorize attachment.
constexpr std::array almanac_capture_windows{
    DiskWindow{0x61222e0, 152, 0x6122ee0},  // swap-chain wrapper dispatch table
    DiskWindow{0x60bdd10, 64, 0x60be910},  // typed direct queue dispatch table
    DiskWindow{0x3babc30, 38, 0x3bac830},  // base Present dispatch and CPU counter
    DiskWindow{0x3babc60, 37, 0x3bac860},  // post-Present index update
    DiskWindow{0x3b7fbf0, 116, 0x3b807f0},  // typed queue Signal wrapper
    DiskWindow{0x40f4ed0, 608, 0x40f5ad0},  // ordinary resize and buffer reacquisition
    DiskWindow{0x40f53b0, 979, 0x40f5fb0},  // creation entry through the native chain query
    DiskWindow{0x40f5783, 1017, 0x40f6383},  // creation completion and native bool return
    DiskWindow{0x61222c0, 16, 0x6122ec0},  // IID used for the native chain query
    DiskWindow{0x40f4cb0, 36, 0x40f58b0},  // destructor and direct teardown call
    DiskWindow{0x40f5b80, 588, 0x40f6780},  // complete direct teardown wrapper
    DiskWindow{0x3bd46dc, 25, 0x3bd52dc},  // owner and mode-one dispatch
    DiskWindow{0x40f5dd0, 607, 0x40f69d0},  // Present, Signal and wrapper tail
};
static_assert(std::ranges::all_of(almanac_capture_windows, [](const DiskWindow& window) {
    return window.rva < pinned_image_size && window.bytes <= pinned_image_size - window.rva;
}));
constexpr DiskDigest almanac_capture_profile{
    0xf6, 0xdc, 0x90, 0xcd, 0x4d, 0x83, 0x8c, 0x4e, 0xec, 0xff, 0x5f, 0x0f, 0x38, 0xd0, 0x99, 0x99,
    0xe3, 0xaf, 0x83, 0xe4, 0xbd, 0xe3, 0xcf, 0x6b, 0x8f, 0x4e, 0x62, 0x69, 0x07, 0x9f, 0x01, 0xa3,
};


constexpr std::streamoff updated_almanac_image_size = 335440280;
constexpr std::array updated_almanac_windows{
    DiskWindow{0x619f2e0, 152, 0x619fee0},  // swap-chain wrapper dispatch table
    DiskWindow{0x6139e00, 64, 0x613aa00},  // typed direct queue dispatch table
    DiskWindow{0x3c259d0, 38, 0x3c265d0},  // base Present dispatch and CPU counter
    DiskWindow{0x3c25a00, 37, 0x3c26600},  // post-Present index update
    DiskWindow{0x3bf95b0, 116, 0x3bfa1b0},  // typed queue Signal wrapper
    DiskWindow{0x4172290, 608, 0x4172e90},  // ordinary resize and buffer reacquisition
    DiskWindow{0x4172770, 979, 0x4173370},  // creation entry through the native chain query
    DiskWindow{0x4172b43, 1017, 0x4173743},  // creation completion and native bool return
    DiskWindow{0x619f3f8, 16, 0x619fff8},  // IID used for the native chain query
    DiskWindow{0x4172070, 36, 0x4172c70},  // destructor and direct teardown call
    DiskWindow{0x4172f40, 588, 0x4173b40},  // complete direct teardown wrapper
    DiskWindow{0x3c4e44c, 25, 0x3c4f04c},  // owner and mode-one dispatch
    DiskWindow{0x4173190, 607, 0x4173d90},  // Present, Signal and wrapper tail
    DiskWindow{0x313f527, 72, 0x3140127},  // XInput state call and returned packet comparison
};
constexpr DiskDigest updated_almanac_header{
    0xb1, 0xdc, 0xc4, 0x8a, 0xf8, 0xeb, 0x86, 0xf3, 0x21, 0xb3, 0xa5, 0x4f, 0x37, 0xc7, 0xc2, 0xed,
    0xde, 0x0f, 0x85, 0x69, 0xfc, 0x89, 0xca, 0xaa, 0x22, 0x59, 0x99, 0xa8, 0x52, 0x25, 0xbd, 0xa8,
};
constexpr DiskDigest updated_almanac_profile{
    0xb6, 0x46, 0x0d, 0x51, 0xd6, 0x76, 0xc0, 0x12, 0x4d, 0x88, 0x60, 0xb8, 0x92, 0xa6, 0x71, 0x72,
    0x76, 0x64, 0x59, 0x57, 0x6a, 0x3e, 0x1b, 0xb1, 0x0a, 0x6b, 0x62, 0x07, 0x40, 0x6b, 0x6f, 0x7a,
};

constexpr std::array current_almanac_windows{
    DiskWindow{0x61a4268, 152, 0x61a4e68},  // swap-chain wrapper dispatch table
    DiskWindow{0x613f190, 64, 0x613fd90},  // typed direct queue dispatch table
    DiskWindow{0x3c29f20, 38, 0x3c2ab20},  // base Present dispatch and CPU counter
    DiskWindow{0x3c29f50, 37, 0x3c2ab50},  // post-Present index update
    DiskWindow{0x3bfdb00, 116, 0x3bfe700},  // typed queue Signal wrapper
    DiskWindow{0x4176830, 608, 0x4177430},  // ordinary resize and buffer reacquisition
    DiskWindow{0x4176d10, 979, 0x4177910},  // creation entry through the native chain query
    DiskWindow{0x41770e3, 1017, 0x4177ce3},  // creation completion and native bool return
    DiskWindow{0x61a4660, 16, 0x61a5260},  // IID used for the native chain query
    DiskWindow{0x4176610, 36, 0x4177210},  // destructor and direct teardown call
    DiskWindow{0x41774e0, 588, 0x41780e0},  // complete direct teardown wrapper
    DiskWindow{0x3c5299c, 25, 0x3c5359c},  // owner and mode-one dispatch
    DiskWindow{0x4177730, 607, 0x4178330},  // Present, Signal and wrapper tail
    DiskWindow{0x3143a57, 72, 0x3144657},  // XInput state call and returned packet comparison
};
constexpr DiskDigest current_almanac_header{
    0xf4, 0x3e, 0x2f, 0xe6, 0xfa, 0xd8, 0x5b, 0x77, 0x9f, 0x71, 0x10, 0xe0, 0x12, 0x48, 0x0e, 0xae,
    0xf5, 0x64, 0x1f, 0xbe, 0x39, 0xa5, 0xfe, 0xb1, 0x9f, 0x95, 0x1a, 0x7e, 0x03, 0x0e, 0xf7, 0x98,
};
constexpr DiskDigest current_almanac_profile{
    0x3d, 0x54, 0xd4, 0x5f, 0xc8, 0x33, 0x6a, 0xef, 0x8f, 0xed, 0xfe, 0xfc, 0x80, 0x67, 0xeb, 0xf5,
    0x97, 0x56, 0x96, 0x67, 0x15, 0x13, 0x0c, 0xcd, 0x8d, 0x90, 0x95, 0x54, 0xc8, 0xb7, 0x74, 0x14,
};

constexpr std::array patch_206_almanac_windows{
    DiskWindow{0x632f968, 152, 0x6330568},
    DiskWindow{0x62cc9f0, 64, 0x62cd5f0},
    DiskWindow{0x3d8a100, 38, 0x3d8ad00},
    DiskWindow{0x3d8a130, 37, 0x3d8ad30},
    DiskWindow{0x3d5dcc0, 116, 0x3d5e8c0},
    DiskWindow{0x42e4bd0, 608, 0x42e57d0},
    DiskWindow{0x42e50b0, 979, 0x42e5cb0},
    DiskWindow{0x42e5483, 1017, 0x42e6083},
    DiskWindow{0x632fd48, 16, 0x6330948},
    DiskWindow{0x42e49b0, 36, 0x42e55b0},
    DiskWindow{0x42e5880, 588, 0x42e6480},
    DiskWindow{0x3db302c, 25, 0x3db3c2c},
    DiskWindow{0x42e5ad0, 607, 0x42e66d0},
    DiskWindow{0x3295747, 72, 0x3296347},
    DiskWindow{0x3d8a160, 15, 0x3d8ad60},

};
constexpr DiskDigest patch_206_almanac_header{
    0xb2,0x40,0xff,0xd2,0x9b,0x69,0x8f,0x53,0x44,0x6e,0x68,0xb7,0x9b,0x54,0x71,0x59,0x37,0x79,0xe,0xb9,0x2e,0xae,0xbb,0x30,0xbf,0xa9,0xf9,0x76,0x33,0x5d,0x7,0x82
};
constexpr DiskDigest patch_206_almanac_profile{
    0xe5,0xc4,0xcf,0x55,0x7f,0x52,0x69,0x37,0xb6,0x78,0x39,0x2,0xd,0x6f,0x3b,0xf0,0x37,0x4,0xf6,0x45,0xc7,0x47,0x2,0xb3,0x9c,0xfe,0x66,0xef,0x29,0xa6,0xb8,0xcb
};

struct AlmanacImageProfile {
    AlmanacGameBuild build;
    std::streamoff disk_size;
    std::span<const DiskWindow> windows;
    DiskDigest header;
    DiskDigest digest;
    std::uint64_t startup_begin;
    std::uint64_t startup_end;
    std::string_view description;
};
constexpr std::array updated_almanac_profiles{
    AlmanacImageProfile{AlmanacGameBuild::steam_26636972, updated_almanac_image_size,
        updated_almanac_windows, updated_almanac_header, updated_almanac_profile,
        0x7ac4000, 0x14045064, "Steam 26636972 Almanac disk profile matched"},
    AlmanacImageProfile{AlmanacGameBuild::steam_26776744, 326610840,
        current_almanac_windows, current_almanac_header, current_almanac_profile,
        0x7acb000, 0x137da7fc, "Steam 26776744 Almanac disk profile matched"},
    // Natural deferred-loader continuation witnessed on this exact private image.
    AlmanacImageProfile{AlmanacGameBuild::steam_27031466, 333369752,
        patch_206_almanac_windows, patch_206_almanac_header, patch_206_almanac_profile,
        0xcc96357, 0xcc96358, "Steam 27031466 Almanac disk profile matched"},
};

// Relocation-free code and name windows from the locally audited 9.7.4 proxy.
// Windows can rewrite PE32+ ImageBase in the mapped header. Actual addresses
// are based on the mapped allocation, so exclude only that eight-byte field.
constexpr std::array loader_route_windows{
    DiskWindow{0, 0x150, 0},
    DiskWindow{0, 0x2a8, 0x158},
    DiskWindow{0, 1024, 0x1f0a0},
    DiskWindow{0, 1024, 0x1f4a0},
    DiskWindow{0, 1024, 0x1f8a0},
    DiskWindow{0, 0xe0, 0x1fca0},
    // Four independent forwarding entries between InterlockedCompareExchange and Sleep
    // are outside the deferred loader routes and can carry live detours.
    DiskWindow{0, 0x3a, 0x1fe40},
    DiskWindow{0, 27, 0x2188a},  // InitializeASI resolution and indirect call
    DiskWindow{0, 5, 0x30df3},  // direct plugin loader call
    DiskWindow{0, 5, 0x21d7f},  // enumeration to plugin loader
    DiskWindow{0, 5, 0x21e5f},
    DiskWindow{0, 5, 0x30ea7},  // deferred loader to enumeration
    DiskWindow{0, 5, 0x30f67},
    DiskWindow{0, 5, 0x31053},
    DiskWindow{0, 23, 0x3339c},  // dispatcher claim and plugin load
    DiskWindow{0, 14, 0x8c050},  // InitializeASI export name
    DiskWindow{0, 1024, 0x8c540},
    DiskWindow{0, 80, 0x8c940},
};
constexpr DiskDigest loader_route_profile{
    0x9a, 0x32, 0x04, 0x9a, 0x0f, 0xb8, 0xd8, 0x19, 0x07, 0x7a, 0xf7, 0x14, 0x98, 0x90, 0x12, 0x71,
    0xa4, 0xfc, 0x5f, 0x25, 0x16, 0xd1, 0x8f, 0x9c, 0x89, 0xbb, 0x0e, 0x2a, 0x28, 0x85, 0x08, 0x9e,
};
struct DeferredWrapper {
    std::uint32_t return_rva;
    std::string_view name;
};
constexpr std::array deferred_wrappers{
    DeferredWrapper{0x1f0cd, "AcquireSRWLockExclusive"},
    DeferredWrapper{0x1f2a8, "CreateEventA"},
    DeferredWrapper{0x1f308, "CreateEventW"},
    DeferredWrapper{0x1f371, "CreateFileA"},
    DeferredWrapper{0x1f3e1, "CreateFileW"},
    DeferredWrapper{0x1f44d, "FindFirstFileA"},
    DeferredWrapper{0x1f4b1, "FindFirstFileExA"},
    DeferredWrapper{0x1f521, "FindFirstFileExW"},
    DeferredWrapper{0x1f58d, "FindFirstFileW"},
    DeferredWrapper{0x1f5ed, "FindNextFileA"},
    DeferredWrapper{0x1f64d, "FindNextFileW"},
    DeferredWrapper{0x1f887, "GetCmdArguments"},
    DeferredWrapper{0x1f8d8, "GetCommandLineA"},
    DeferredWrapper{0x1f918, "GetCommandLineW"},
    DeferredWrapper{0x1f958, "GetCurrentProcessId"},
    DeferredWrapper{0x1f9a6, "GetFileAttributesA"},
    DeferredWrapper{0x1fa04, "GetFileAttributesExA"},
    DeferredWrapper{0x1fa74, "GetFileAttributesExW"},
    DeferredWrapper{0x1fad6, "GetFileAttributesW"},
    DeferredWrapper{0x1fb1d, "GetModuleHandleA"},
    DeferredWrapper{0x1fb5d, "GetModuleHandleW"},
    DeferredWrapper{0x1fba4, "GetProcAddress"},
    DeferredWrapper{0x1fbfc, "GetShortPathNameA"},
    DeferredWrapper{0x1fc4d, "GetStartupInfoA"},
    DeferredWrapper{0x1fc8d, "GetStartupInfoW"},
    DeferredWrapper{0x1fccd, "GetSystemInfo"},
    DeferredWrapper{0x1fd0d, "GetSystemTimeAsFileTime"},
    DeferredWrapper{0x1fd5b, "InterlockedCompareExchange"},
    DeferredWrapper{0x1fe6c, "Sleep"},
};

// Ultimate ASI Loader 10.0.2, from the current installation. Both the explicit
// plugin list and ordinary directory enumeration call InitializeASI. Its two
// GetCommandLineW wrappers use different deferred triggers; one tail-jumps to
// the dispatcher and leaves no intermediate return frame.
constexpr std::array updated_loader_route_windows{
    DiskWindow{0, 0x158, 0},
    DiskWindow{0, 0x2a0, 0x160},  // exclude the relocatable PE ImageBase
    DiskWindow{0, 53, 0x282e6},   // InitializeASI resolution and call
    DiskWindow{0, 10, 0x3114e},   // dispatcher to plugin load
    DiskWindow{0, 0x30, 0x3170b}, // deferred trigger claim and call
    DiskWindow{0, 0x121, 0x326f0}, // alternate trigger and dispatcher tail jump
    DiskWindow{0, 32, 0x2c890},   // GetCommandLineW wrapper
    DiskWindow{0, 14, 0x112848},  // InitializeASI
    DiskWindow{0, 16, 0x122db0},  // GetCommandLineW
    DiskWindow{0, 27, 0x28b19},   // directory plugin InitializeASI call
    DiskWindow{0, 5, 0x28cc1},    // directory helper to plugin load
    DiskWindow{0, 5, 0x283cc},    // enumeration to directory helper
    DiskWindow{0, 0x85, 0x2f480}, // alternate GetCommandLineW deferred wrapper
};
constexpr DiskDigest updated_loader_route_profile{
    0x73, 0xe6, 0x25, 0x2c, 0x46, 0x6c, 0x87, 0x6a, 0xef, 0x19, 0x00, 0xbd, 0xa3, 0x69, 0x0d, 0xc1,
    0x52, 0x29, 0x59, 0xd4, 0x51, 0xb5, 0x80, 0x0d, 0xf8, 0x26, 0xb1, 0xf7, 0x23, 0x7c, 0xcc, 0x0d,
};

struct Hasher {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;

    ~Hasher()
    {
        if (hash) {
            BCryptDestroyHash(hash);
        }
        if (algorithm) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    }
};

template<class ReadWindow>
HostStatus check_windows(std::span<const DiskWindow> windows, const DiskDigest& expected, ReadWindow read)
{
    Hasher hasher;
    if (BCryptOpenAlgorithmProvider(&hasher.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0
            || BCryptCreateHash(hasher.algorithm, &hasher.hash, nullptr, 0, nullptr, 0, 0) < 0) {
        return HostStatus::crypto_error;
    }

    std::array<std::uint8_t, 1686> bytes{};
    for (const auto& window : windows) {
        if (window.bytes > bytes.size() || !read(window, std::span(bytes).first(window.bytes))) {
            return HostStatus::unreadable;
        }
        if (BCryptHashData(hasher.hash, bytes.data(), window.bytes, 0) < 0) {
            return HostStatus::crypto_error;
        }
    }
    DiskDigest observed{};
    if (BCryptFinishHash(hasher.hash, observed.data(), static_cast<ULONG>(observed.size()), 0) < 0) {
        return HostStatus::crypto_error;
    }
    return observed == expected ? HostStatus::matching_disk_profile : HostStatus::different_profile;
}

std::size_t read_current_image(void* module, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    auto remaining = bytes;
    while (!remaining.empty()) {
        const auto* source = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address));
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(source, &info, sizeof(info)) != sizeof(info) || info.AllocationBase != module
            || info.Type != MEM_IMAGE || info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
            return 0;
        }
        const auto region_base = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        if (address < region_base || address - region_base >= info.RegionSize) {
            return 0;
        }
        const auto chunk = std::min<std::size_t>(remaining.size(), info.RegionSize - (address - region_base));
        SIZE_T copied = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), source, remaining.data(), chunk, &copied) || copied != chunk) {
            return 0;
        }
        address += chunk;
        remaining = remaining.subspan(chunk);
    }
    return bytes.size();
}

LoadedImageStatus inspect_mapped_image(
    std::span<const DiskWindow> windows, const DiskDigest& profile, std::uint64_t image_base,
    NativeRangeReader read, void* context, const DiskDigest& expected_header = loaded_header_profile)
{
    if (image_base != pinned_image_base) {
        return LoadedImageStatus::different_base;
    }
    if (!read) {
        return LoadedImageStatus::unavailable_range;
    }
    const auto read_window = [=](const DiskWindow& window, std::span<std::uint8_t> destination) {
        return read(context, image_base + window.rva, destination) == destination.size();
    };
    const auto header = check_windows(loaded_header_window, expected_header, read_window);
    const auto result = header == HostStatus::matching_disk_profile
        ? check_windows(windows, profile, read_window) : header;
    switch (result) {
    case HostStatus::matching_disk_profile: return LoadedImageStatus::matching_profile;
    case HostStatus::different_profile: return LoadedImageStatus::different_profile;
    case HostStatus::crypto_error: return LoadedImageStatus::crypto_error;
    default: return LoadedImageStatus::unavailable_range;
    }
}

LoadedImageStatus inspect_current_image(std::span<const DiskWindow> windows, const DiskDigest& profile)
{
    const auto module = GetModuleHandleW(nullptr);
    if (!module) {
        return LoadedImageStatus::unavailable_range;
    }
    return inspect_mapped_image(windows, profile, reinterpret_cast<std::uintptr_t>(module),
                                read_current_image, module);
}

template<class Policy>
void append_policy(std::ostringstream& report, const char* name, PROCESS_MITIGATION_POLICY kind)
{
    Policy policy{};
    report << ", " << name << '=';
    if (GetProcessMitigationPolicy(GetCurrentProcess(), kind, &policy, sizeof(policy))) {
        report << "0x" << std::hex << policy.Flags;
    } else {
        const auto error = GetLastError();
        report << "unavailable(" << std::dec << error << ')';
    }
}

const char* describe_loaded_image(LoadedImageStatus status) noexcept
{
    switch (status) {
    case LoadedImageStatus::matching_profile: return "loaded profile matched";
    case LoadedImageStatus::different_base: return "loaded image base differs";
    case LoadedImageStatus::unavailable_range: return "loaded image range unavailable";
    case LoadedImageStatus::different_profile: return "loaded profile differs";
    case LoadedImageStatus::crypto_error: return "loaded image SHA-256 unavailable";
    }
    return "unrecognized loaded image state";
}

struct GameProfiles {
    HostStatus host;
    std::optional<HostStatus> climate_capture{};
};

GameProfiles inspect_game_profiles(const std::filesystem::path& image, bool check_climate)
{
    if (_wcsicmp(image.filename().c_str(), L"CrimsonDesert.exe") != 0) {
        return {HostStatus::other_process};
    }
    std::ifstream file(image, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() < 0) {
        return {HostStatus::unreadable};
    }
    if (file.tellg() != image_size) {
        return {HostStatus::wrong_size};
    }

    const auto read = [&file](const DiskWindow& window, std::span<std::uint8_t> destination) {
        return file.seekg(window.offset)
            && file.read(reinterpret_cast<char*>(destination.data()), static_cast<std::streamsize>(destination.size()));
    };
    const auto host = check_windows(disk_windows, disk_profile, read);
    if (host != HostStatus::matching_disk_profile || !check_climate) {
        return {host};
    }
    return {host, check_windows(climate_capture_windows, climate_capture_profile, read)};
}

}  // namespace

HostStatus inspect_game_file(const std::filesystem::path& image)
{
    return inspect_game_profiles(image, false).host;
}

ClimateImageStatus inspect_climate_image(std::uint64_t image_base, NativeRangeReader read, void* context)
{
    return inspect_mapped_image(climate_capture_windows, climate_capture_profile, image_base, read, context);
}

ClimateImageStatus inspect_current_climate_image()
{
    return inspect_current_image(climate_capture_windows, climate_capture_profile);
}

LoadedImageStatus inspect_field_image(std::uint64_t image_base, NativeRangeReader read, void* context)
{
    return inspect_mapped_image(field_capture_windows, field_capture_profile, image_base, read, context);
}

LoadedImageStatus inspect_current_field_image()
{
    return inspect_current_image(field_capture_windows, field_capture_profile);
}

#ifdef PYWEL_WATER_MEMBERSHIP_DIAGNOSTIC
std::optional<NativeWaterMembershipRoute> inspect_current_water_membership_route()
{
    if (inspect_current_field_image() != LoadedImageStatus::matching_profile) {
        return std::nullopt;
    }
    const auto module = GetModuleHandleW(nullptr);
    return inspect_native_water_membership_route(reinterpret_cast<std::uintptr_t>(module), read_current_image, module);
}

std::optional<NativeSelectedActorRetentionRoute> inspect_current_water_selected_actor_route()
{
    const auto module = GetModuleHandleW(nullptr);
    return inspect_native_selected_actor_retention_route(
        reinterpret_cast<std::uintptr_t>(module), read_current_image, module);
}
#endif

std::optional<AlmanacGameBuild> inspect_updated_almanac_file(const std::filesystem::path& image)
{
    if (_wcsicmp(image.filename().c_str(), L"CrimsonDesert.exe") != 0) {
        return std::nullopt;
    }
    std::ifstream file(image, std::ios::binary | std::ios::ate);
    if (!file) {
        return std::nullopt;
    }
    const auto size = file.tellg();
    const auto profile = std::ranges::find_if(updated_almanac_profiles, [size](const auto& entry) {
        return entry.disk_size == size;
    });
    if (profile == updated_almanac_profiles.end()) {
        return std::nullopt;
    }
    const auto read = [&file](const DiskWindow& window, std::span<std::uint8_t> destination) {
        return file.seekg(window.offset)
            && file.read(reinterpret_cast<char*>(destination.data()), static_cast<std::streamsize>(destination.size()));
    };
    if (check_windows(loaded_header_window, profile->header, read) != HostStatus::matching_disk_profile
        || check_windows(profile->windows, profile->digest, read) != HostStatus::matching_disk_profile) {
        return std::nullopt;
    }
    return profile->build;
}

LoadedImageStatus inspect_almanac_image(std::uint64_t image_base, NativeRangeReader read, void* context,
                                       AlmanacGameBuild build)
{
    if (build != AlmanacGameBuild::steam_26480954) {
        const auto profile = std::ranges::find(updated_almanac_profiles, build, &AlmanacImageProfile::build);
        if (profile == updated_almanac_profiles.end()) {
            return LoadedImageStatus::different_profile;
        }
        return inspect_mapped_image(profile->windows, profile->digest, image_base, read, context, profile->header);
    }
    return inspect_mapped_image(almanac_capture_windows, almanac_capture_profile, image_base, read, context);
}

LoadedImageStatus inspect_current_almanac_image(AlmanacGameBuild build)
{
    const auto module = GetModuleHandleW(nullptr);
    return module ? inspect_almanac_image(reinterpret_cast<std::uintptr_t>(module), read_current_image, module, build)
                  : LoadedImageStatus::unavailable_range;
}

const char* describe_host(HostStatus status) noexcept
{
    switch (status) {
    case HostStatus::matching_disk_profile: return "disk profile matched";
    case HostStatus::other_process: return "other process";
    case HostStatus::unreadable: return "executable unreadable";
    case HostStatus::wrong_size: return "unexpected executable size";
    case HostStatus::different_profile: return "disk profile differs";
    case HostStatus::crypto_error: return "SHA-256 unavailable";
    }
    return "unrecognized host state";
}

StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory)
{
    const auto profiles = inspect_game_profiles(image, true);
    StartupStatus status{profiles.host};
    status.climate_capture = profiles.climate_capture;
    if (status.host != HostStatus::matching_disk_profile) {
        status.updated_almanac_profile = inspect_updated_almanac_file(image);
        if (!status.updated_almanac_profile) {
            return status;
        }
    }

    const auto water = read_water_profile_file(plugin_directory);
    switch (water.status) {
    case LocalProfileFileStatus::missing:
        status.water = StartupWaterStatus::default_water;
        status.water_preferences = WaterPreferences{};
        break;
    case LocalProfileFileStatus::unreadable:
        status.water = StartupWaterStatus::profile_unreadable;
        break;
    case LocalProfileFileStatus::invalid:
        status.water = StartupWaterStatus::invalid_profile;
        break;
    case LocalProfileFileStatus::loaded:
        status.water = StartupWaterStatus::profile_loaded;
        status.water_preferences = water.preferences;
        break;
    }

    const auto file = read_calendar_profile_file(plugin_directory);
    status.profile = file.profile;
    switch (file.status) {
    case CalendarProfileFileStatus::missing:
        status.calendar = StartupCalendarStatus::default_calendar;
        status.profile.settings = CalendarSettings{};
        return status;
    case CalendarProfileFileStatus::unreadable:
        status.calendar = StartupCalendarStatus::profile_unreadable;
        return status;
    case CalendarProfileFileStatus::invalid:
        status.calendar = StartupCalendarStatus::invalid_profile;
        return status;
    case CalendarProfileFileStatus::loaded:
        break;
    }

    status.fixed = read_calendar(*status.profile.settings, std::nullopt);
    status.calendar = status.fixed ? StartupCalendarStatus::fixed_season : StartupCalendarStatus::waiting_for_day;
    return status;
}


StartupLoaderRoute inspect_loader_route(std::uint64_t loader_base, std::span<void* const> frames,
                                       NativeRangeReader read, void* context)
{
    constexpr auto image_end = updated_loader_route_windows.back().rva + updated_loader_route_windows.back().bytes;
    if (!read || loader_base == 0 || loader_base > (std::numeric_limits<std::uint64_t>::max)() - image_end) {
        return {"proxy image unavailable"};
    }
    const auto at = [&](std::size_t index, std::uint32_t rva) {
        return reinterpret_cast<std::uintptr_t>(frames[index]) == loader_base + rva;
    };
    const auto read_window = [&](const DiskWindow& window, std::span<std::uint8_t> bytes) {
        return read(context, loader_base + window.rva, bytes) == bytes.size();
    };
    if (!frames.empty() && (at(0, 0x2831a) || at(0, 0x28b32))) {
        std::size_t dispatcher = 1;
        if (at(0, 0x28b32)) {
            if (frames.size() < 3 || !at(1, 0x28cc6) || !at(2, 0x283d1)) {
                return {"updated proxy directory chain differs"};
            }
            dispatcher = 3;
        }
        if (frames.size() <= dispatcher + 1 || !at(dispatcher, 0x31157)) {
            return {"updated proxy deferred chain differs"};
        }
        std::size_t origin = dispatcher + 2;
        if (at(dispatcher + 1, 0x31733)) {
            if (frames.size() <= dispatcher + 2 || !at(dispatcher + 2, 0x2c8a5)) {
                return {"updated proxy deferred chain differs"};
            }
            ++origin;
        } else if (!at(dispatcher + 1, 0x2f4f8)) {
            return {"updated proxy deferred chain differs"};
        }
        switch (check_windows(updated_loader_route_windows, updated_loader_route_profile, read_window)) {
        case HostStatus::matching_disk_profile: return {"GetCommandLineW", origin};
        case HostStatus::different_profile: return {"updated proxy fingerprint differs"};
        case HostStatus::crypto_error: return {"proxy SHA-256 unavailable"};
        default: return {"updated proxy window unreadable"};
        }
    }
    if (frames.empty() || !at(0, 0x218a1)) {
        return {"initializer return differs"};
    }
    if (frames.size() < 4) {
        return {"deferred chain truncated"};
    }

    std::size_t load_frame = 1;
    if (at(1, 0x21d84) || at(1, 0x21e64)) {
        if (frames.size() < 5) {
            return {"enumerated chain truncated"};
        }
        load_frame = 2;
        if (!at(2, 0x30eac) && !at(2, 0x30f6c) && !at(2, 0x31058)) {
            return {"enumeration return differs"};
        }
    } else if (!at(1, 0x30df8)) {
        return {"plugin-loader return differs"};
    }
    if (!at(load_frame + 1, 0x333b3)) {
        return {"dispatcher return differs"};
    }
    const auto wrapper_frame = load_frame + 2;
    const auto wrapper = std::ranges::find_if(deferred_wrappers, [&](const DeferredWrapper& candidate) {
        return at(wrapper_frame, candidate.return_rva);
    });
    if (wrapper == deferred_wrappers.end()) {
        return {"wrapper return differs"};
    }
    switch (check_windows(loader_route_windows, loader_route_profile, read_window)) {
    case HostStatus::matching_disk_profile: return {wrapper->name, wrapper_frame + 1};
    case HostStatus::different_profile: return {"proxy fingerprint differs"};
    case HostStatus::crypto_error: return {"proxy SHA-256 unavailable"};
    default: return {"proxy window unreadable"};
    }
}

bool matches_almanac_startup(const StartupLoaderRoute& route, std::span<void* const> frames,
                             std::uint64_t game_base, AlmanacGameBuild build) noexcept
{
    if (game_base != pinned_image_base || route.description != "GetCommandLineW"
        || !route.origin_frame || frames.size() <= route.origin_frame) {
        return false;
    }
    const auto caller = reinterpret_cast<std::uintptr_t>(frames[route.origin_frame]);
    if (build != AlmanacGameBuild::steam_26480954) {
        // The update uses several GetCommandLineW thunks in its entry-point
        // section. The witnessed proxy route identifies the deferred call.
        const auto profile = std::ranges::find(updated_almanac_profiles, build, &AlmanacImageProfile::build);
        return profile != updated_almanac_profiles.end()
            && caller >= game_base + profile->startup_begin && caller < game_base + profile->startup_end;
    }
    return caller == game_base + 0x87e48e1;
}

bool matches_27031466_startup_site(std::uint64_t game_base, NativeRangeReader read, void* context) noexcept
{
    // This admits only the witnessed deferred-loader call for installing guarded
    // callbacks. Game operations still require their own natural phase and owners.
    constexpr std::uint32_t site = 0xcc96326;
    constexpr std::array<std::uint8_t, 48> expected{0x48,0x8d,0xa4,0x24,0xf8,0xff,0xff,0xff,0x48,0x83,0xc4,0xf8,0x48,0x89,0x34,0x24,0x48,0x31,0xf6,0x48,0xb,0x35,0x17,0x0,0x1a,0xfb,0x48,0x81,0xc6,0xa4,0x9d,0x13,0xfb,0x48,0x89,0xb4,0x24,0x8,0x0,0x0,0x0,0x5e,0xff,0x25,0x1a,0xd,0x37,0x7};
    std::array<std::uint8_t, expected.size()> actual{};
    std::array<std::uint8_t, 8> operand{};
    return game_base == pinned_image_base && read
        && read(context, game_base + site, actual) == actual.size() && actual == expected
        && read(context, game_base + 0x7e36357, operand) == operand.size()
        && native_bytes::value_at<std::uint64_t>(operand, 0) == game_base + 0xcc96357 + 82600540;
}

std::string describe_current_startup_witness(std::span<void* const> frames, const void* direct_caller,
                                             bool* qualified_almanac_startup, AlmanacGameBuild build)
{
    std::ostringstream report;
    report << "loader route=";
    HMODULE proxy = nullptr;
    const auto direct = std::ranges::find(frames, direct_caller);
    if (direct_caller) {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          static_cast<LPCWSTR>(direct_caller), &proxy);
    }

    StartupLoaderRoute route{"caller image unavailable"};
    if (!direct_caller || direct == frames.end()) {
        route = {"caller missing from capture"};
    } else if (proxy) {
        frames = frames.subspan(static_cast<std::size_t>(direct - frames.begin()));
        route = inspect_loader_route(reinterpret_cast<std::uintptr_t>(proxy), frames, read_current_image, proxy);
    }
    report << route.description;

    const auto game = GetModuleHandleW(nullptr);
    if (qualified_almanac_startup) {
        *qualified_almanac_startup = matches_almanac_startup(route, frames, reinterpret_cast<std::uint64_t>(game), build);
        if (*qualified_almanac_startup && build != AlmanacGameBuild::steam_26480954) {
            MEMORY_BASIC_INFORMATION origin{};
            *qualified_almanac_startup = VirtualQuery(frames[route.origin_frame], &origin, sizeof(origin))
                == sizeof(origin) && origin.AllocationBase == game && origin.State == MEM_COMMIT
                && origin.Type == MEM_IMAGE && !(origin.Protect & PAGE_GUARD)
                && (origin.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
        }
        if (*qualified_almanac_startup && build == AlmanacGameBuild::steam_27031466) {
            *qualified_almanac_startup = matches_27031466_startup_site(
                reinterpret_cast<std::uint64_t>(game), read_current_image, game);
        }
    }
    const auto append_frame = [&](const void* frame) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(frame, &info, sizeof(info)) != sizeof(info) || info.Type != MEM_IMAGE
                || info.State != MEM_COMMIT) {
            report << '?';
        } else if (info.AllocationBase == proxy || info.AllocationBase == game) {
            report << (info.AllocationBase == proxy ? "caller" : "game") << "+0x" << std::hex
                   << reinterpret_cast<std::uintptr_t>(frame) - reinterpret_cast<std::uintptr_t>(info.AllocationBase);
        } else {
            report << "other-image";
        }
    };
    if (route.origin_frame != 0) {
        report << " from ";
        if (frames.size() > route.origin_frame) {
            append_frame(frames[route.origin_frame]);
        } else {
            report << '?';
        }
    } else {
        report << ", direct=";
        append_frame(direct_caller);
        report << ", returns=";
        const auto count = std::min<std::size_t>(frames.size(), 6);
        for (std::size_t index = 0; index < count; ++index) {
            if (index != 0) {
                report << '/';
            }
            append_frame(frames[index]);
        }
        if (count == 0) {
            report << "none";
        }
    }
    append_policy<PROCESS_MITIGATION_DYNAMIC_CODE_POLICY>(report, "dynamic-code flags", ProcessDynamicCodePolicy);
    append_policy<PROCESS_MITIGATION_CONTROL_FLOW_GUARD_POLICY>(report, "CFG flags", ProcessControlFlowGuardPolicy);
    append_policy<PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY>(report, "shadow-stack flags", ProcessUserShadowStackPolicy);
    return report.str();
}

std::string describe_startup(const StartupStatus& status)
{
    std::string message = describe_host(status.host);
    if (status.updated_almanac_profile) {
        const auto profile = std::ranges::find(
            updated_almanac_profiles, *status.updated_almanac_profile, &AlmanacImageProfile::build);
        if (profile != updated_almanac_profiles.end()) {
            message = profile->description;
        }
    }
    switch (status.calendar) {
    case StartupCalendarStatus::not_checked:
        break;
    case StartupCalendarStatus::default_calendar:
        message += ", no profile, waiting for a confirmed field day";
        break;
    case StartupCalendarStatus::profile_unreadable:
        message += ", calendar profile unreadable";
        break;
    case StartupCalendarStatus::invalid_profile:
        message += ", calendar profile refused (";
        message += status.profile.error;
        if (status.profile.line != 0) {
            message += " on line " + std::to_string(status.profile.line);
        }
        message += ')';
        break;
    case StartupCalendarStatus::waiting_for_day:
        message += ", waiting for a confirmed field day";
        break;
    case StartupCalendarStatus::fixed_season:
        if (status.fixed) {
            constexpr std::array<std::string_view, 4> names{"Spring", "Summer", "Autumn", "Winter"};
            const auto index = static_cast<std::size_t>(status.fixed->season);
            if (index < names.size()) {
                message += ", fixed season requested ";
                message += names[index];
            }
        }
        break;
    }
    switch (status.water) {
    case StartupWaterStatus::not_checked:
        break;
    case StartupWaterStatus::default_water:
        message += ", water defaults requested";
        break;
    case StartupWaterStatus::profile_unreadable:
        message += ", water profile unreadable";
        break;
    case StartupWaterStatus::invalid_profile:
        message += ", water profile refused";
        break;
    case StartupWaterStatus::profile_loaded:
        message += ", water profile accepted";
        break;
    }
    if (status.climate_capture) {
        message += ", climate capture ";
        message += describe_host(*status.climate_capture);
        if (status.climate_image) {
            message += ", ";
            message += describe_loaded_image(*status.climate_image);
        }
    }
    if (status.field_image) {
        message += ", field capture ";
        message += describe_loaded_image(*status.field_image);
    }
    if (!status.almanac_status.empty()) {
        message += ", Almanac ";
        message += status.almanac_status;
    }
    if (!status.nas_water_status.empty()) {
        message += "; Nas River ";
        message += status.nas_water_status;
    }
    if (!status.season_sampler_status.empty()) {
        message += "; season sampler ";
        message += status.season_sampler_status;
    }
    if (!status.fishing_status.empty()) {
        message += ", ";
        message += status.fishing_status;
    }
    if (!status.startup_witness.empty()) {
        message += ", ";
        message += status.startup_witness;
    }
    if (status.host == HostStatus::matching_disk_profile) {
        message += ", native observation detached";
    }
    return message;
}

}  // namespace pywel
