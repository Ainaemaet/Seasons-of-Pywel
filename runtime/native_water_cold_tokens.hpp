#pragma once

// Adapted from the verified project-authored Build 199 watercoldtokens197.h.
#include <cstddef>
#include <cstdint>

// Layout is selected by the host's independently qualified executable contract.
// 2.04.08 Cold ctor39FC230 writes floating-point data at1B8; concrete cleanup
// virtual3B8 ->10C5EC00 retires only1B0. Summer retains its separate array ABI.
namespace pywel::water_cold_tokens {
inline constexpr uintptr_t ColdVtableRva=0x6094E38,SummerVtableRva=0x6093528;
inline constexpr uintptr_t CleanupCallerRva=0x39E5E94;
enum class Layout:uint8_t { LegacyTwoTokens,SingleToken20405 };
inline bool Supported(Layout value){
    return value==Layout::LegacyTwoTokens||value==Layout::SingleToken20405;
}
struct Tokens {
    uint64_t primary=UINT64_MAX,secondary=UINT64_MAX;
    unsigned lanes=0;
    unsigned Present()const{return unsigned(primary!=UINT64_MAX)+unsigned(lanes==2&&secondary!=UINT64_MAX);}
};
template<class Read> bool Inspect(Layout layout,uintptr_t attachment,Read read,Tokens& output){
    Tokens next;
    if(!Supported(layout)||attachment<0x10000||attachment>0x00007FFFFFFEFFFFull-0x1BF)return false;
    next.lanes=layout==Layout::SingleToken20405?1u:2u;
    if(!read(&next.primary,attachment+0x1B0,8)||
       (next.lanes==2&&!read(&next.secondary,attachment+0x1B8,8)))return false;
    output=next;return true;
}
}
