#pragma once
#include "nas_diagnostics.hpp"
#include <cstring>

namespace pywel::native_token_status_observation {
using Native = bool (*)(void*);
inline constexpr std::uintptr_t entry = 0x3bdfcb0;
inline constexpr std::array<std::uint8_t,38> body{0x48,0x83,0xec,0x28,0x48,0x8b,0x91,0xb0,0x1,0x0,0x0,0x48,0x8d,0xd,0xc6,0xe4,0x4d,0x3,0x48,0x8b,0x5,0xbf,0xe4,0x4d,0x3,0xff,0x50,0x78,0x84,0xc0,0xf,0x95,0xc0,0x48,0x83,0xc4,0x28,0xc3};

// Passive entry/return observation only: forward the game's actual call once.
// A remembered address is a filter, not an authority for native operations.
template<class Read,class GetError,class SetError,class Emit>
bool observe(void* self, Native forward, std::uintptr_t image, std::uintptr_t caller,
             Read read, GetError get_error, SetError set_error, Emit emit) noexcept
{
    const auto address=reinterpret_cast<std::uintptr_t>(self);
    bool watched=nas_diagnostics::owned_call_depth != 0;
    for (const auto& target:nas_diagnostics::watched_attachments)
        watched |= address && target.load(std::memory_order_relaxed)==address;
    if (!watched) return forward(self);
    const auto incoming=get_error();
    const auto word=[&](std::uintptr_t at,std::uint64_t& value) {
        if(at<0x10000 || at>0x00007ffffffefff7ull) return false;
        std::array<std::uint8_t,8> bytes{};
        if(read(at,bytes)!=bytes.size()) return false;
        std::memcpy(&value,bytes.data(),8);return true;
    };
    const auto copy=[&](std::array<std::uint64_t,3>& result) {
        std::uint64_t cell=0,header=0;
        if(!word(address,result[0]) || (result[0]!=image+0x62a3840 && result[0]!=image+0x62a2370)
           || !word(address+0x1b0,result[1]) || !word(address+0x20,cell) || !word(cell+8,header)
           || header<0x10028) return false;
        result[2]=header-0x28;return true;
    };
    std::array<std::uint64_t,3> before{},after{};
    const bool copied_before=copy(before);
    set_error(incoming);
    const bool result=forward(self);
    const auto outgoing=get_error();
    const bool copied_after=copy(after);
    const auto validity=static_cast<unsigned>(copied_before)|(static_cast<unsigned>(copied_after)<<1);
    const std::array<std::uint64_t,10> values{address,before[0],before[1],before[2],after[0],after[1],after[2],result,
        caller>=image ? caller-image : caller,validity};
    const std::uint16_t code=validity!=3 ? 3 : before!=after ? 2 : result ? 1 : 0;
    emit(code,values);
    set_error(outgoing);return result;
}
}  // namespace pywel::native_token_status_observation
