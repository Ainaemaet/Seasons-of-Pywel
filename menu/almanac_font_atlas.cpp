#include "almanac_font_atlas.hpp"

#include <imgui.h>

#include <algorithm>

namespace pywel::menu {

AlmanacFontAtlas::AlmanacFontAtlas(ID3D12CommandQueue& queue) noexcept : queue_(queue) {}

void AlmanacFontAtlas::Generation::clear() noexcept
{
    pixels.clear();
    atlas_id = 0;
    state = State::empty;
}

void AlmanacFontAtlas::Generation::abandon() noexcept
{
    switch (state) {
    case State::captured:
        clear();
        break;
    case State::uploading:
    case State::ready:
        state = State::discard;
        break;
    case State::published:
        state = State::retire;
        break;
    default:
        break;
    }
}

void AlmanacFontAtlas::drop_atlas(int atlas_id) noexcept
{
    for (auto& generation : generations_) {
        if (generation.atlas_id == atlas_id) {
            generation.abandon();
        }
    }
}

bool AlmanacFontAtlas::observe(std::span<ImTextureData* const> textures) noexcept
{
    if (stopping_) {
        return false;
    }

    // ImGui can discard a never-published texture without issuing WantDestroy.
    for (auto& generation : generations_) {
        if (generation.atlas_id != 0 && std::none_of(textures.begin(), textures.end(), [&](const ImTextureData* texture) {
                return texture && texture->UniqueID == generation.atlas_id;
            })) {
            generation.abandon();
        }
    }
    for (auto* texture : textures) {
        if (!texture || texture->UniqueID <= 0 || !observe_texture(*texture)) {
            return false;
        }
    }
    return true;
}

bool AlmanacFontAtlas::observe_texture(ImTextureData& texture) noexcept
{
    if (texture.BackendUserData) {
        return false;
    }
    switch (texture.Status) {
    case ImTextureStatus_OK:
        return binding(texture.GetTexID()).has_value();
    case ImTextureStatus_WantDestroy:
    case ImTextureStatus_Destroyed:
        drop_atlas(texture.UniqueID);
        texture.SetTexID(ImTextureID_Invalid);
        texture.SetStatus(ImTextureStatus_Destroyed);
        return true;
    case ImTextureStatus_WantCreate:
    case ImTextureStatus_WantUpdates:
        break;
    default:
        return false;
    }

    constexpr auto limit = static_cast<int>(AlmanacD3D12FontUpload::max_dimension);
    const bool has_id = texture.GetTexID() != ImTextureID_Invalid;
    if (has_id != (texture.Status == ImTextureStatus_WantUpdates)
        || (has_id && !binding(texture.GetTexID()))
        || texture.Format != ImTextureFormat_RGBA32 || texture.BytesPerPixel != 4 || !texture.Pixels
        || texture.Width <= 0 || texture.Height <= 0 || texture.Width > limit || texture.Height > limit) {
        return false;
    }
    const auto width = static_cast<std::uint32_t>(texture.Width);
    const auto height = static_cast<std::uint32_t>(texture.Height);
    const auto pixels = std::as_bytes(std::span(texture.Pixels, static_cast<std::size_t>(texture.GetSizeInBytes())));
    Generation* empty = nullptr;
    for (auto& generation : generations_) {
        if (generation.state == State::empty) {
            if (!empty) {
                empty = &generation;
            }
            continue;
        }
        if (generation.atlas_id != texture.UniqueID) {
            continue;
        }
        if (generation.state == State::captured || generation.state == State::uploading) {
            return true;
        }
        if (generation.state != State::ready) {
            continue;
        }
        if (generation.width != width || generation.height != height || !std::ranges::equal(generation.pixels, pixels)) {
            // ImGui can add glyphs while the earlier snapshot is on the queue.
            generation.state = State::discard;
            continue;
        }
        const auto descriptor = generation.upload.binding();
        if (!descriptor) {
            return false;
        }
        for (auto& old : generations_) {
            if (old.state == State::published && old.atlas_id == texture.UniqueID) {
                old.state = State::retire;
            }
        }
        generation.state = State::published;
        generation.pixels.clear();
        texture.SetTexID(descriptor->gpu_descriptor);
        texture.SetStatus(ImTextureStatus_OK);
        return true;
    }

    if (empty) {
        try {
            empty->pixels.assign(pixels.begin(), pixels.end());
        } catch (...) {
            return false;
        }
        empty->width = width;
        empty->height = height;
        empty->atlas_id = texture.UniqueID;
        empty->state = State::captured;
    }
    return true;
}

std::optional<AlmanacFontBinding> AlmanacFontAtlas::binding(std::uint64_t texture_id) const noexcept
{
    for (const auto& generation : generations_) {
        if (generation.state == State::published) {
            const auto current = generation.upload.binding();
            if (current && current->gpu_descriptor == texture_id) {
                return current;
            }
        }
    }
    return std::nullopt;
}

bool AlmanacFontAtlas::maintain() noexcept
{
    bool ok = true;
    for (auto& generation : generations_) {
        switch (generation.state) {
        case State::captured:
            if (generation.upload.submit(&queue_, generation.width, generation.height, generation.pixels)
                    == AlmanacFontSubmission::rejected) {
                generation.clear();
                ok = false;
            } else {
                generation.state = State::uploading;
            }
            break;
        case State::uploading: {
            const auto status = generation.upload.poll();
            if (status == AlmanacFontStatus::ready) {
                generation.state = State::ready;
            } else if (status == AlmanacFontStatus::device_lost) {
                generation.state = State::discard;
                ok = false;
            }
            break;
        }
        case State::discard:
            if (generation.upload.try_release()) {
                generation.clear();
            }
            break;
        case State::retire:
            if (generation.upload.try_release_after_draws()) {
                generation.clear();
            }
            break;
        default:
            break;
        }
    }
    return ok;
}

bool AlmanacFontAtlas::try_shutdown() noexcept
{
    stopping_ = true;
    for (auto& generation : generations_) {
        generation.abandon();
    }
    maintain();
    return std::ranges::all_of(generations_, [](const Generation& generation) { return generation.state == State::empty; });
}

}  // namespace pywel::menu
