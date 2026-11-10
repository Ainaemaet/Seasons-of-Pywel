#include "native_frame.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {

using namespace pywel::menu;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template<std::size_t Size>
void put(std::array<std::uint8_t, Size>& bytes, std::size_t offset, std::uint64_t value)
{
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void check_frame_owner()
{
    constexpr std::uint64_t window = 0x1000;
    constexpr std::uint64_t wrapper_address = 0x2000;
    constexpr std::uint64_t queue_owner_address = 0x3000;
    constexpr std::uint64_t graphics_owner_address = 0x4000;
    constexpr std::uint64_t factory = 0x5000;
    constexpr std::uint64_t queue = 0x6000;
    constexpr std::uint64_t chain1 = 0x7000;
    constexpr std::uint64_t chain4 = 0x7100;
    constexpr std::uint64_t device = 0x8000;
    std::array<std::uint8_t, 0xb0> wrapper{};
    std::array<std::uint8_t, 0x3f0> queue_owner{};
    std::array<std::uint8_t, 0x958> graphics_owner{};
    put(wrapper, 0x08, window);
    put(wrapper, 0x38, queue_owner_address);
    put(wrapper, 0x40, graphics_owner_address);
    put(wrapper, 0xa8, chain4);
    put(queue_owner, 0x3e8, queue);
    put(graphics_owner, 0x950, factory);
    NativeAlmanacFrameCreation creation{
        {{1, {wrapper_address, wrapper}}, {queue_owner_address, queue_owner}},
        {graphics_owner_address, graphics_owner},
        0x40f62fc, 0, factory, window, queue, chain1, 0x40f6378, 0, chain1, chain4, 0, device, device
    };
    NativeAlmanacPresent present{creation.frame, 0x40f6b0b, chain4, 0};
    NativeAlmanacTeardown teardown{creation.frame.chain, 0x40f6780};
    NativeAlmanacFrameOwner owner{window};
    require(!owner.matches_present(present), "unbound frame admitted");
    require(!NativeAlmanacFrameOwner{0}.accept_creation(creation), "missing game HWND admitted");
    require(!NativeAlmanacFrameOwner{window + 1}.accept_creation(creation), "another window admitted");

    auto invalid = creation;
    invalid.create_call_rva = 0x40f616b;
    require(!owner.accept_creation(invalid), "assisted creation admitted through the direct route");
    invalid = creation;
    invalid.create_result = -1;
    require(!owner.accept_creation(invalid), "failed creation admitted");
    invalid = creation;
    invalid.query_result = -1;
    require(!owner.accept_creation(invalid), "failed QueryInterface admitted");
    invalid = creation;
    invalid.query_receiver = chain4;
    require(!owner.accept_creation(invalid), "QueryInterface on another chain admitted");
    invalid = creation;
    invalid.queue_type = 2;
    require(!owner.accept_creation(invalid), "non-direct queue admitted");
    invalid = creation;
    invalid.chain_device_identity++;
    require(!owner.accept_creation(invalid), "different queue and swap-chain devices admitted");
    invalid = creation;
    invalid.factory_receiver++;
    require(!owner.accept_creation(invalid), "unrelated factory admitted");
    invalid = creation;
    invalid.frame.queue_owner.bytes = invalid.frame.queue_owner.bytes.first(0x3ef);
    require(!owner.accept_creation(invalid), "truncated queue owner admitted");

    require(owner.accept_creation(creation), "direct game chain refused");
    require(owner.matches_present(present), "active game Present refused");
    require(!owner.accept_creation(creation), "second creation silently replaced the active binding");
    auto wrong_present = present;
    wrong_present.receiver = chain1;
    require(!owner.matches_present(wrong_present), "different chain receiver admitted");
    wrong_present = present;
    wrong_present.call_rva = 0x40f6b39;
    require(!owner.matches_present(wrong_present), "frame statistics call admitted as Present");
    wrong_present = present;
    wrong_present.flags = 1;
    require(!owner.matches_present(wrong_present), "DXGI test present admitted as a frame");
    wrong_present = present;
    wrong_present.frame.chain.wrapper.address++;
    require(!owner.matches_present(wrong_present), "unrelated wrapper admitted");
    wrong_present = present;
    wrong_present.frame.chain.generation++;
    require(!owner.matches_present(wrong_present), "uncaptured generation admitted");
    put(wrapper, 0x08, window + 1);
    require(!owner.matches_present(present), "window replacement admitted");
    put(wrapper, 0x08, window);
    put(wrapper, 0xa8, chain1);
    require(!owner.matches_present(present), "swap-chain replacement admitted");
    put(wrapper, 0xa8, chain4);
    put(queue_owner, 0x3e8, queue + 1);
    require(!owner.matches_present(present), "replacement queue admitted during Present");

    auto wrong_teardown = teardown;
    wrong_teardown.entry_rva = 0x40f680d;
    require(!owner.accept_teardown(wrong_teardown), "unrelated entry retired the chain");
    wrong_teardown = teardown;
    wrong_teardown.chain.generation++;
    require(!owner.accept_teardown(wrong_teardown), "another generation retired the chain");
    require(owner.accept_teardown(teardown), "teardown refused after queue replacement");
    require(!owner.matches_present(present), "retired frame admitted");
    require(!owner.accept_creation(creation), "retired generation rebound at the same addresses");

    put(queue_owner, 0x3e8, queue);
    creation.frame.chain.generation++;
    require(owner.accept_creation(creation), "new generation at reused addresses refused");
    require(!owner.matches_present(present), "delayed old Present admitted after rebind");
    require(!owner.accept_teardown(teardown), "delayed old teardown retired the new binding");
    present.frame.chain.generation = creation.frame.chain.generation;
    require(owner.matches_present(present), "current Present refused after rebind");
}

}  // namespace

int main()
try {
    check_frame_owner();
    std::cout << "Verified direct Almanac creation, Present ownership and swap-chain retirement\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
