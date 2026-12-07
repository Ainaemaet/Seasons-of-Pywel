#pragma once
#include <array>
#include <cstdint>

namespace pywel {
struct ResidentClimateTexture;
struct ActiveClientField;
void trace_native_terrain_copy(std::uintptr_t list,std::uintptr_t destination,std::uintptr_t source,std::uintptr_t caller) noexcept;
bool matches_nas_submission(std::uintptr_t queue, std::uintptr_t list, std::uintptr_t caller) noexcept;
void record_native_nas_write(std::uintptr_t context,std::uintptr_t owner,std::uintptr_t resource,std::uintptr_t list) noexcept;
bool prepare_native_nas_write(std::uintptr_t context,std::uintptr_t owner,std::uintptr_t resource,std::uintptr_t list) noexcept;
void finish_native_nas_write(std::uintptr_t context,std::uintptr_t owner,std::uintptr_t resource,std::uintptr_t list,unsigned count) noexcept;
void track_nas_close(std::uintptr_t base, std::uintptr_t list, std::uintptr_t resource) noexcept;
struct NasTerminalTextureState {
    std::uintptr_t owner, graphics, resource;
    std::array<std::uint32_t, 6> words;
    std::array<std::uint32_t, 2> local_dependency;
    bool requires_sdk_layout;
};
void record_nas_terminal_layout(std::uintptr_t list, const NasTerminalTextureState& state) noexcept;
enum class NasTextureCheck : unsigned {
    current = 0, missing_proof, identity, unreadable, subresources, changed_words, legacy_layout, layout_mismatch,
    missing_sdk_layout
};
NasTextureCheck check_nas_terminal_texture(const NasTerminalTextureState& state,
    std::array<std::uint32_t, 6>& published, unsigned& subresources) noexcept;
struct NasSnowTextureStamp;
void request_nas_refresh(const NasSnowTextureStamp* stamp) noexcept;
bool pending_nas_refresh() noexcept;
void trace_native_terrain_execute(std::uintptr_t queue,unsigned count,const void* const* lists,std::uintptr_t caller) noexcept;
bool install_terrain_observers(std::uintptr_t image) noexcept;
void trace_terrain_field(const ResidentClimateTexture* target, const ActiveClientField* field,
    std::uint64_t revision, unsigned rows, unsigned cover) noexcept;
}
