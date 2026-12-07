#include <cstdint>
#include <cstdio>

namespace {

using Entry = void (*)(void*, void*, std::uint8_t, std::uint8_t);
constexpr std::uint64_t scene = 0x1122334455667788, attachment = 0x8877665544332211;
constexpr std::uint64_t mesh = 0x876543219abcdef0;
constexpr std::uint8_t flag0 = 0xa6, flag1 = 0x9b;
unsigned calls = 0;
bool valid = true;
bool throw_now = false;

}  // namespace

extern "C" void pywel_scene_registration_entry(void*, void*, std::uint8_t, std::uint8_t);
void fixture_scene_call(void*, void*, std::uint8_t, std::uint8_t, Entry, std::uint64_t);
extern "C" const std::uint8_t fixture_scene_return;

namespace pywel {

void pywel_forward_scene_registration(
    void* receiver, void* attached, std::uint8_t first, std::uint8_t second,
    std::uint64_t caller, std::uint64_t caller_mesh)
{
    ++calls;
    valid &= reinterpret_cast<std::uintptr_t>(receiver) == scene
        && reinterpret_cast<std::uintptr_t>(attached) == attachment && first == flag0 && second == flag1
        && caller == reinterpret_cast<std::uintptr_t>(&fixture_scene_return) && caller_mesh == mesh;
    if (throw_now) {
        throw 57;
    }
}

}  // namespace pywel

int main()
{
    const auto invoke = [] {
        fixture_scene_call(reinterpret_cast<void*>(scene), reinterpret_cast<void*>(attachment), flag0, flag1,
                           pywel_scene_registration_entry, mesh);
    };
    invoke();
    throw_now = true;
    try {
        invoke();
        return 1;
    } catch (int error) {
        if (error != 57) {
            return 2;
        }
    }
    throw_now = false;
    invoke();
    if (!valid || calls != 3) {
        return 3;
    }
    std::puts("Verified the exact Scene entry caller, full RBX Mesh identity, four native arguments, and unwind.");
    return 0;
}
