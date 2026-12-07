#pragma once

#include "native_clock.hpp"
#include "native_season_sampler.hpp"
#include <cmath>

namespace pywel {

struct NasSnowPosition {
    ActiveWeatherLayer world;
    std::uint64_t map, words;
    std::size_t cell;
    std::array<float, 2> xz;
    std::uint8_t snow_byte;
};

// Serialized by the graphics observer. Counts game command opportunities; a
// command list may still be reset or discarded before GPU submission.
class NasSnowCadence {
public:
    static constexpr unsigned upload = 1, shader_transition = 2, changed = 4;
    void clear() noexcept { anchor_.reset(); }
    void command(std::uint64_t resource, unsigned event) noexcept {
        if (anchor_ && resource == texture_.resource) events_ |= event;
    }
    std::optional<unsigned> sample(const NasSnowPosition& position, const ResidentClimateTexture& texture,
        const FieldClockInstant& time, std::uint64_t revision, std::uint64_t wall_ms) noexcept {
        if (position.world != texture.world || !texture.resource
            || !std::isfinite(position.xz[0]) || !std::isfinite(position.xz[1])) {
            clear();
            return {};
        }
        const bool continuous = anchor_ && texture == texture_ && time.field() == field_ && revision == revision_
            && position.map == anchor_->map && position.words == anchor_->words && position.cell == anchor_->cell
            && wall_ms - last_wall_ <= 500 && time.milliseconds() > last_game_
            && time.milliseconds() - last_game_ <= 60000
            && std::abs(position.xz[0] - anchor_->xz[0]) <= 0.5f
            && std::abs(position.xz[1] - anchor_->xz[1]) <= 0.5f;
        std::optional<unsigned> result;
        if (continuous) {
            if (position.snow_byte != anchor_->snow_byte) events_ |= changed;
            if (wall_ms - start_wall_ >= 10000) result = events_;
        }
        if (!continuous || result.has_value()) {
            anchor_ = position;
            texture_ = texture;
            field_ = time.field();
            revision_ = revision;
            start_wall_ = wall_ms;
            events_ = 0;
        }
        last_wall_ = wall_ms;
        last_game_ = time.milliseconds();
        return result;
    }
private:
    std::optional<NasSnowPosition> anchor_;
    ResidentClimateTexture texture_{};
    NativeFieldIdentity field_{};
    std::uint64_t revision_{}, start_wall_{}, last_wall_{}, last_game_{};
    unsigned events_{};
};

#if defined(_WIN32) && defined(PYWEL_REGIONAL_SNOW)
void sample_nas_snow_cadence(const std::optional<NasSnowPosition>& position,
    const std::optional<ResidentClimateTexture>& texture, const std::optional<FieldClockInstant>& time,
    std::uint64_t revision, std::uint64_t wall_ms) noexcept;
unsigned nas_snow_cadence_reports() noexcept;
#endif
}
