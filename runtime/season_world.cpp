#include "season_world.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <tuple>
#include <utility>

namespace pywel {
namespace {

bool valid_calendar_settings(const CalendarSettings& settings) noexcept
{
    return static_cast<std::size_t>(settings.first_season) < settings.season_days.size()
        && std::ranges::all_of(settings.season_days, [](unsigned days) { return days <= max_calendar_season_days; })
        && read_calendar(settings, 1).has_value();
}

std::optional<SeasonReading> read_field_calendar(
    const CalendarSettings& settings, const NativeFieldCapture& field) noexcept
{
    const auto clock = decode_native_field_time(field.registered_time);
    const auto day = clock ? std::optional<std::int64_t>{clock->day} : std::nullopt;
    return read_calendar(settings, day);
}

bool valid_water_identity(const AuthoredWaterIdentity& body) noexcept
{
    return (body.root == WaterArchiveRoot::base || body.root == WaterArchiveRoot::dlc_01)
        && body.pami_path.starts_with("leveldata/hda/") && body.pami_path.ends_with(".pami")
        && std::ranges::any_of(body.scene_uuid, [](auto byte) { return byte != 0; });
}

bool walkable_ice(IceCover ice) noexcept
{
    return ice == IceCover::thick || ice == IceCover::solid;
}

bool valid_opening(const ThawOpening& opening) noexcept
{
    return std::isfinite(opening.world_x) && std::isfinite(opening.world_z)
        && opening.radius >= 0.5 && opening.radius <= 8.0
        && opening.world_x + opening.radius > opening.world_x
        && opening.world_z + opening.radius > opening.world_z;
}

bool cell_contains_opening(std::span<const WaterFootprintPoint> boundary, const ThawOpening& circle) noexcept
{
    constexpr std::size_t max_vertices = 64;
    if (boundary.size() < 3 || boundary.size() > max_vertices
        || !std::ranges::all_of(boundary, [](const auto& point) {
               return std::isfinite(point.world_x) && std::isfinite(point.world_z);
           })) {
        return false;
    }

    double interior_sign = 0;
    for (std::size_t i = 0; i < boundary.size(); ++i) {
        const auto next = (i + 1) % boundary.size();
        const auto& start = boundary[i];
        const auto& end = boundary[next];
        const auto dx = end.world_x - start.world_x;
        const auto dz = end.world_z - start.world_z;
        const auto length = std::hypot(dx, dz);
        if (!std::isnormal(length)) {
            return false;
        }

        const auto normal_x = -dz / length;
        const auto normal_z = dx / length;
        const auto clearance = [&](double x, double z, double minimum) {
            const auto local_x = x - start.world_x;
            const auto local_z = z - start.world_z;
            const auto distance = normal_x * local_x + normal_z * local_z;
            // Reject close calls due to roundoff or a nearly degenerate edge.
            const auto scale = std::max({1.0, length, std::abs(local_x), std::abs(local_z)});
            const auto margin = 32.0 * std::numeric_limits<double>::epsilon() * scale;
            return std::isfinite(distance) && std::abs(distance) > minimum + margin ? distance : 0.0;
        };
        const auto center_distance = clearance(circle.world_x, circle.world_z, circle.radius);
        if (i == 0) {
            interior_sign = std::copysign(1.0, center_distance);
        }
        if (center_distance * interior_sign <= 0) {
            return false;
        }

        // Every other vertex must be strictly on the same side as the disc.
        // This rejects concave and self-intersecting input in either winding.
        for (std::size_t j = 0; j < boundary.size(); ++j) {
            if (j != i && j != next
                && clearance(boundary[j].world_x, boundary[j].world_z, 0) * interior_sign <= 0) {
                return false;
            }
        }
    }
    return true;
}

double cross_xz(ThawBoundaryOffset a, ThawBoundaryOffset b) noexcept
{
    return a.x * b.z - a.z * b.x;
}

double ray_side(ThawBoundaryOffset ray, ThawBoundaryOffset point) noexcept
{
    const auto side = cross_xz(ray, point);
    const auto roundoff = 32.0 * std::numeric_limits<double>::epsilon()
        * std::max(std::abs(point.x), std::abs(point.z));
    return std::abs(side) <= roundoff ? 0.0 : side;
}

struct ShorelineExit {
    ThawBoundaryOffset point;
    std::size_t edge_start;
};

std::optional<ShorelineExit> shoreline_exit(
    std::span<const ThawBoundaryOffset> shore, ThawBoundaryOffset ray) noexcept
{
    for (std::size_t i = 0; i < shore.size(); ++i) {
        const auto a = shore[i];
        const auto b = shore[(i + 1) % shore.size()];
        const auto side_a = ray_side(ray, a);
        const auto side_b = ray_side(ray, b);
        // A counterclockwise shoreline crosses the forward ray from right to
        // left. If it meets a corner, reuse that exact point on both sides.
        if (side_a <= 0.0 && side_b > 0.0) {
            if (side_a == 0.0) {
                return ShorelineExit{a, i};
            }
            const auto fraction = -side_a / (side_b - side_a);
            if (!(fraction > 0.0 && fraction < 1.0)) {
                return std::nullopt;
            }
            return ShorelineExit{{std::lerp(a.x, b.x, fraction), std::lerp(a.z, b.z, fraction)}, i};
        }
    }
    return std::nullopt;
}

bool valid_water_request(const WaterChangeRequest& request) noexcept
{
    return request.revision != 0 && request.field.generation != 0 && request.field.index != 0xffff
        && valid_water_identity(request.body)
        && valid_ice_cover(request.target.ice) && valid_water_level_offset(request.target.level_offset)
        && (!request.target.opening || (walkable_ice(request.target.ice) && valid_opening(*request.target.opening)));
}

using WaterBodyKey = std::tuple<WaterArchiveRoot, std::string_view, std::array<std::uint8_t, 16>>;

WaterBodyKey water_body_key(const AuthoredWaterIdentity& body) noexcept
{
    return {body.root, body.pami_path, body.scene_uuid};
}

std::optional<IceCover> fixed_water_cover(WaterKind kind, IceCover selected) noexcept
{
    switch (kind) {
    case WaterKind::sea: return IceCover::open;
    case WaterKind::lake_or_pond:
    case WaterKind::river:
    case WaterKind::swamp: return selected;
    case WaterKind::unknown: return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace

std::optional<MarkedThawOpening> MarkedThawOpening::qualify(
    const WaterFootprint& authored, const RegisteredWaterFootprint& registered, ThawOpening circle)
{
    if (!valid_opening(circle) || !valid_water_identity(authored.body) || authored.body != registered.cell.body
        || registered.field.generation == 0 || registered.field.index == 0xffff
        || !valid_water_level_offset(authored.level_offset) || authored.level_offset != registered.cell.level_offset
        || !cell_contains_opening(authored.boundary, circle) || !cell_contains_opening(registered.cell.boundary, circle)) {
        return std::nullopt;
    }
    return MarkedThawOpening{authored, registered.field, circle};
}

std::optional<SeasonWorldPlan> evaluate_season_world(
    const CalendarSettings& settings, const SeasonWorldSnapshot& snapshot, const WaterSettings& water_settings)
{
    const auto fixed_ice = water_settings.fixed_ice;
    const auto& opening = water_settings.thaw_opening;
    if (!is_qualified_native_field(snapshot.field) || !valid_water_level_offset(water_settings.fixed_level_offset)
        || (fixed_ice && !valid_ice_cover(*fixed_ice))) {
        return std::nullopt;
    }
    const auto calendar = read_field_calendar(settings, snapshot.field);
    if (!fixed_ice && (!calendar || snapshot.baseline_climate.size() != climate_texels)) {
        return std::nullopt;
    }

    std::vector<WaterSite> sites;
    sites.reserve(snapshot.water.size());
    for (const auto& site : snapshot.water) {
        const auto& source = site.source;
        if (!source || source->registered_field != snapshot.field.before.identity
            || source->registered != source->authored || !valid_water_identity(source->authored)) {
            sites.push_back({WaterKind::unknown, std::nullopt, std::nullopt});
            continue;
        }
        if (fixed_ice) {
            sites.push_back({site.kind, std::nullopt, site.depth_m});
            continue;
        }
        const auto authored = sample_climate_day_high(snapshot.baseline_climate, site.world_x, site.world_z);
        const auto high = authored ? compose_day_high(*calendar, {
            *authored, site.climate, site.regional_adjustment_c, site.cold_wave_c, site.deep_snow_cooling_c,
        }) : std::nullopt;
        sites.push_back({site.kind, high, site.depth_m});
    }
    std::vector<std::optional<IceCover>> covers;
    if (fixed_ice) {
        covers.reserve(sites.size());
        for (const auto& site : sites) {
            covers.push_back(fixed_water_cover(site.kind, *fixed_ice));
        }
    } else {
        auto automatic = choose_connected_auto_ice(calendar->season, sites, snapshot.contacts);
        if (!automatic) {
            return std::nullopt;
        }
        covers = std::move(*automatic);
    }

    std::optional<std::size_t> opening_body;
    if (opening && opening->field() == snapshot.field.before.identity
        && opening->level_offset() == water_settings.fixed_level_offset) {
        for (std::size_t i = 0; i < sites.size(); ++i) {
            if (sites[i].kind != WaterKind::unknown
                    && snapshot.water[i].source->authored == opening->body()) {
                if (opening_body) {
                    opening_body.reset();
                    break;
                }
                opening_body = i;
            }
        }
    }

    std::vector<std::optional<WaterTarget>> water;
    water.reserve(covers.size());
    for (std::size_t i = 0; i < covers.size(); ++i) {
        const auto offset = sites[i].kind == WaterKind::sea ? 0.0 : water_settings.fixed_level_offset;
        std::optional<ThawOpening> circle;
        if (opening_body == i && covers[i] && walkable_ice(*covers[i])) {
            circle = opening->circle();
        }
        water.push_back(covers[i] ? std::optional{WaterTarget{*covers[i], offset, circle}} : std::nullopt);
    }

    std::vector<std::optional<CurtainCover>> curtains;
    curtains.reserve(snapshot.upstream_feeds.size());
    for (const auto upstream : snapshot.upstream_feeds) {
        if (!upstream) {
            curtains.emplace_back(std::nullopt);
            continue;
        }
        if (*upstream >= covers.size()) {
            return std::nullopt;
        }
        const auto cover = covers[*upstream];
        if (!cover) {
            curtains.emplace_back(std::nullopt);
            continue;
        }
        curtains.emplace_back(walkable_ice(*cover) ? CurtainCover::frozen : CurtainCover::flowing);
    }
    return SeasonWorldPlan{calendar, std::move(water), std::move(curtains)};
}

std::optional<SeasonalClimatePlan> prepare_seasonal_climate_plan(
    const CalendarSettings& settings, const NativeFieldCapture& field,
    std::span<const std::uint8_t> baseline, const ClimateUploadObservation& original_upload,
    ClimateTexelRect area)
{
    if (!is_qualified_native_field(field)) {
        return std::nullopt;
    }
    const auto calendar = read_field_calendar(settings, field);
    if (!calendar) {
        return std::nullopt;
    }
    auto transfer = prepare_climate_shift(baseline, original_upload, area, calendar->temperature_shift_c);
    if (!transfer) {
        return std::nullopt;
    }
    return SeasonalClimatePlan{field.before.identity, *calendar, std::move(*transfer)};
}

std::optional<SeasonalFieldPlan> plan_seasonal_field(
    const CalendarSettings& settings, SeasonWorldSnapshot snapshot,
    const WaterSettings& water_settings, const OriginalClimateMap& original, ClimateTexelRect area)
{
    snapshot.baseline_climate = original.cpu_words();
    auto world = evaluate_season_world(settings, snapshot, water_settings);
    if (!world) {
        return std::nullopt;
    }
    std::optional<SeasonalClimateRequest> climate;
    if (world->calendar) {
        climate = SeasonalClimateRequest{
            snapshot.field.before.identity, original.texture(), area, world->calendar->temperature_shift_c
        };
    }
    return SeasonalFieldPlan{snapshot.field.before.identity, std::move(*world), climate,
                             FieldClockInstant::capture(snapshot.field)};
}

std::optional<ClimateTransfer> prepare_pending_field_climate(
    const SeasonalClimateRequest& requested, const std::optional<SeasonalClimateRequest>& current,
    const OriginalClimateMap& original, const std::optional<SeasonalClimateRequest>& available)
{
    if (current != requested || available == requested || requested.texture != original.texture()) {
        return std::nullopt;
    }
    return original.prepare_shift(requested.area, requested.shift_c);
}

SeasonSession::SeasonSession(std::optional<CalendarSettings> settings, NativeFieldClockBuild build) noexcept
    : settings_(settings), fields_(build)
{
}

bool SeasonSession::update_calendar_settings(const CalendarSettings& settings) noexcept
{
    if (!valid_calendar_settings(settings)) {
        return false;
    }
    if (settings_ != settings) {
        settings_ = settings;
        requested_climate_.reset();
    }
    return true;
}

std::optional<RoutedClientFieldSelection> SeasonSession::select_field(
    const ClientFieldFrame& frame, const NativeFieldSite& site) noexcept
{
    const auto next = frame.select(fields_, site);
    if (next) {
        selected_ = next;
        last_frame_ = 0;
        requested_climate_.reset();
    } else {
        discard_retired_field();
    }
    return next;
}

void SeasonSession::clear_field(const ClientFieldFrame& frame, const NativeFieldSite& site,
                                const RoutedClientFieldSelection& selected) noexcept
{
    if (selected_ == selected) {
        frame.clear(fields_, site, selected);
        discard_retired_field();
    }
}

bool SeasonSession::complete_field(const ClientFieldFrame& frame, const NativeFieldSite& site,
                                   const RoutedClientFieldSelection& selected, std::uint8_t previous_phase) noexcept
{
    if (selected_ != selected) {
        return false;
    }
    const bool complete = frame.complete(fields_, site, selected, previous_phase);
    discard_retired_field();
    return complete;
}

void SeasonSession::observe_current_field(const std::optional<ClientFieldFrame>& frame) noexcept
{
    if (!selected_) {
        return;
    }
    const auto phase = frame && frame->build() == field_clock_build() ? frame->phase(*selected_) : std::nullopt;
    if (phase) {
        fields_.observe_phase(*phase);
    } else {
        fields_.retire(selected_->selection);
    }
    discard_retired_field();
}

void SeasonSession::discard_retired_field() noexcept
{
    if (selected_ && !fields_.tracks(selected_->selection)) {
        selected_.reset();
        requested_climate_.reset();
    }
}

std::optional<NativeFieldCapture> SeasonSession::qualify_frame(const CopiedSeasonFrame& frame) const noexcept
{
    if (selected_ != frame.selection || frame.sequence <= last_frame_
        || frame.before.build() != field_clock_build() || frame.after.build() != field_clock_build()) {
        return std::nullopt;
    }
    const auto before = frame.before.phase(frame.selection);
    const auto after = frame.after.phase(frame.selection);
    if (!before || !after) {
        return std::nullopt;
    }
    const auto clock = frame.clock
        ? frame.after.time(frame.clock->site, frame.clock->producer, frame.clock->selection, frame.clock->record)
        : std::nullopt;
    return fields_.capture(*before, *after, clock);
}

std::optional<SeasonalFieldPlan> SeasonSession::plan(
    const CopiedSeasonFrame& frame, const WaterSettings& water_settings,
    const OriginalClimateMap& original, ClimateTexelRect area)
{
    const auto field = qualify_frame(frame);
    return field ? plan_qualified(frame, *field, water_settings, original, area) : std::nullopt;
}

std::optional<SeasonalFieldPlan> SeasonSession::plan_qualified(
    const CopiedSeasonFrame& frame, const NativeFieldCapture& field, const WaterSettings& water_settings,
    const OriginalClimateMap& original, ClimateTexelRect area)
{
    if (!settings_) {
        return std::nullopt;
    }

    // Only a qualified observation can replace the request. Old field work
    // cannot displace it, and cannot prepare after its lifetime is retired.
    last_frame_ = frame.sequence;
    requested_climate_.reset();
    auto plan = plan_seasonal_field(*settings_,
        {field, {}, frame.water, frame.contacts, frame.upstream_feeds}, water_settings, original, area);
    if (plan) {
        requested_climate_ = plan->climate;
    }
    return plan;
}

std::optional<PreparedSeasonalClimate> SeasonSession::prepare_climate(
    const SeasonalClimateRequest& request, const OriginalClimateMap& original,
    const std::optional<SeasonalClimateRequest>& available) const
{
    if (!fields_.is_current(request.field)) {
        return std::nullopt;
    }
    auto transfer = prepare_pending_field_climate(request, requested_climate_, original, available);
    if (!transfer) {
        return std::nullopt;
    }
    return PreparedSeasonalClimate{request, std::move(*transfer)};
}

bool SeasonSession::revalidate_climate(const PreparedSeasonalClimate& prepared,
                                       const std::optional<ClientFieldFrame>& current_field,
                                       const std::optional<ClimateTextureLifetime>& current_texture) noexcept
{
    observe_current_field(current_field);
    const auto& request = prepared.request();
    return fields_.is_current(request.field) && requested_climate_ == request && current_texture == request.texture
        && prepared.transfer().cpu_words.size() == climate_texels
        && prepared.transfer().rgba_rows.size() == climate_texels * 4;
}

SeasonFieldStream::SeasonFieldStream(SeasonSession& session, std::uint64_t image_base,
                                     std::uint64_t frame_thread) noexcept
    : session_(session), image_base_(image_base), frame_thread_(frame_thread),
      sites_(native_field_clock_sites(session.field_clock_build()))
{
}

void SeasonFieldStream::retire() noexcept
{
    transition_.reset();
    update_.reset();
    session_.observe_current_field(std::nullopt);
}

bool SeasonFieldStream::accept(FieldEventOrder order) noexcept
{
    if (frame_thread_ == 0 || order.thread != frame_thread_ || order.ordinal <= last_event_) {
        return false;
    }
    const bool consecutive = order.ordinal - last_event_ == 1;
    last_event_ = order.ordinal;
    if (!consecutive) {
        retire();
    }
    return consecutive;
}

void SeasonFieldStream::gap(FieldEventOrder order) noexcept
{
    if (accept(order)) {
        retire();
    }
}

bool SeasonFieldStream::begin_transition(
    FieldEventOrder order, const NativeClientFrameCall& call, std::uint64_t stack,
    NativeRangeReader read, void* context) noexcept
{
    if (!accept(order)) {
        return false;
    }
    if (transition_ || update_ || call.call_rva != sites_.transition_call || stack == 0) {
        retire();
        return false;
    }
    const auto frame = ClientFieldFrame::copy_from_call(image_base_, call, read, context, session_.field_clock_build());
    session_.observe_current_field(frame);
    if (!frame) {
        return false;
    }
    transition_ = Transition{call, stack, *frame, std::nullopt};
    return true;
}

bool SeasonFieldStream::begin_store(FieldEventOrder order, const NativeFieldStoreRegisters& store,
                                    NativeRangeReader read, void* context) noexcept
{
    if (!accept(order)) {
        return false;
    }
    if (!transition_ || transition_->returned || transition_->store) {
        retire();
        return false;
    }
    const auto observation = TransitionStoreObservation::capture(
        image_base_, transition_->call, transition_->stack, store, read, context, session_.field_clock_build());
    if (!observation || observation->before().route_ != transition_->frame.route_) {
        retire();
        return false;
    }
    transition_->store = observation;
    return true;
}

std::optional<RoutedClientFieldSelection> SeasonFieldStream::finish_store(
    FieldEventOrder order, std::uint32_t next_rva, std::uint64_t stack, NativeRangeReader read, void* context) noexcept
{
    if (!accept(order)) {
        return std::nullopt;
    }
    // The current executable also reaches the continuation from ordinary
    // phases with no terminal store. Only the actual store opens a witness.
    if (next_rva == sites_.completion_continuation && sites_.shared_completion_continuation()
        && (!transition_ || !transition_->store)) {
        return std::nullopt;
    }
    if (!transition_ || !transition_->store) {
        retire();
        return std::nullopt;
    }
    const auto store = std::exchange(transition_->store, std::nullopt);
    const auto after = store->finish(next_rva, stack, read, context);
    if (!after) {
        retire();
        return std::nullopt;
    }
    const auto& site = store->site();
    const auto selected = session_.selected_;
    if (site.write_rva == sites_.selection_store) {
        if (const auto next = session_.select_field(*after, site)) {
            return next;
        }
    } else if (site.write_rva == sites_.clear_store) {
        if (selected) {
            session_.clear_field(*after, site, *selected);
            session_.observe_current_field(after);
        }
        return std::nullopt;
    } else if (selected) {
        const auto previous = store->before().phase(*selected);
        if (previous && session_.complete_field(*after, site, *selected, previous->phase)) {
            return selected;
        }
    }
    retire();
    return std::nullopt;
}

bool SeasonFieldStream::finish_transition(
    FieldEventOrder order, std::uint32_t return_rva, std::uint64_t stack, NativeRangeReader read, void* context) noexcept
{
    if (!accept(order)) {
        return false;
    }
    if (!transition_ || transition_->returned || transition_->store
        || return_rva != sites_.transition_return() || stack != transition_->stack) {
        retire();
        return false;
    }
    const auto frame = ClientFieldFrame::copy_from_call(
        image_base_, transition_->call, read, context, session_.field_clock_build());
    if (!frame || frame->route_ != transition_->frame.route_) {
        retire();
        return false;
    }
    session_.observe_current_field(frame);
    transition_->frame = *frame;
    transition_->returned = true;
    return true;
}

void SeasonFieldStream::alternate_store(FieldEventOrder order, const NativeFieldStoreRegisters& store,
                                        NativeRangeReader read, void* context) noexcept
{
    if (!accept(order)) {
        return;
    }
    const auto site = copy_alternate_field_store(image_base_, store, read, context, session_.field_clock_build());
    if (!site || transition_ || update_
        || (session_.selected_ && site->receiver == session_.selected_->route.controller)) {
        retire();
    }
}

bool SeasonFieldStream::begin_update(FieldEventOrder order, const NativeClientFrameCall& call,
                                     std::uint64_t stack, NativeRangeReader read, void* context) noexcept
{
    if (!accept(order)) {
        return false;
    }
    if (update_ || !transition_ || !transition_->returned || call.call_rva != sites_.owner_update_call
        || stack != transition_->stack || call.frame_context != transition_->call.frame_context) {
        retire();
        return false;
    }
    const auto transition = std::exchange(transition_, std::nullopt);
    const auto before = ClientFieldFrame::copy_from_call(image_base_, call, read, context, session_.field_clock_build());
    if (!before || !(*before == transition->frame)) {
        retire();
        return false;
    }
    session_.observe_current_field(before);
    const auto selected = session_.selected_;
    if (!selected || !session_.fields_.is_current(selected->selection.identity)) {
        return false;
    }
    update_ = Update{call, stack, *before, *selected, std::nullopt};
    return true;
}

bool SeasonFieldStream::registered_clock(FieldEventOrder order, const NativeRegisteredClockStore& store,
                                         NativeRangeReader read, void* context) noexcept
{
    if (!accept(order) || !update_ || store.producer_frame > update_->stack
        || update_->stack - store.producer_frame != 0x100) {
        return false;
    }
    auto clock = update_->before.copy_registered_clock(image_base_, store, update_->selection, read, context);
    if (!clock) {
        return false;
    }
    if (update_->clock) {
        retire();
        return false;
    }
    update_->clock = std::move(clock);
    return true;
}

std::optional<CopiedSeasonFrame> SeasonFieldStream::finish_update(
    FieldEventOrder order, std::uint32_t return_rva, std::uint64_t stack, NativeRangeReader read, void* context) noexcept
{
    if (!accept(order) || !update_) {
        return std::nullopt;
    }
    if (return_rva != sites_.owner_update_return() || stack != update_->stack) {
        retire();
        return std::nullopt;
    }
    const auto update = std::exchange(update_, std::nullopt);
    const auto after = ClientFieldFrame::copy_from_call(image_base_, update->call, read, context, session_.field_clock_build());
    session_.observe_current_field(after);
    if (!after || session_.selected_ != update->selection) {
        return std::nullopt;
    }
    return CopiedSeasonFrame{update->before, *after, update->selection, order.ordinal, update->clock, {}, {}, {}};
}

FieldCaptureIngress::FieldCaptureIngress(SeasonSession& session, std::uint64_t image_base,
                                         std::uint64_t frame_thread) noexcept
    : stream_(session, image_base, frame_thread), image_base_(image_base), frame_thread_(frame_thread),
      sites_(native_field_clock_sites(session.field_clock_build()))
{
}

void FieldCaptureIngress::report_loss() noexcept
{
    lost_.store(true, std::memory_order_release);
}

bool FieldCaptureIngress::accepting() const noexcept
{
    return !lost_.load(std::memory_order_acquire);
}

bool FieldCaptureIngress::allow_planning(std::uint64_t thread) noexcept
{
    if (thread == 0 || thread != frame_thread_ || observing_) {
        return false;
    }
    if (accepting()) {
        return true;
    }
    if (!retired_) {
        stream_.gap({thread, ++ordinal_});
        retired_ = true;
    }
    return false;
}

bool FieldCaptureIngress::allow_planning(std::uint64_t thread, std::uint64_t sequence) noexcept
{
    return allow_planning(thread) && sequence != 0 && sequence == ordinal_;
}

std::optional<CopiedSeasonFrame> FieldCaptureIngress::observe(
    std::uint64_t thread, const CopiedFieldContext& captured, NativeRangeReader read, void* context) noexcept
{
    if (captured.rip < image_base_ || captured.rip - image_base_ > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    const auto rva = static_cast<std::uint32_t>(captured.rip - image_base_);
    const bool lifecycle = rva == sites_.selection_store || rva == sites_.selection_next()
        || rva == sites_.clear_store || rva == sites_.clear_next()
        || rva == sites_.completion_store
        || (rva == sites_.completion_continuation && !sites_.shared_completion_continuation())
        || rva == sites_.alternate_store;
    if (!lifecycle && rva != sites_.transition_call && rva != sites_.transition_return()
        && rva != sites_.owner_update_call && rva != sites_.owner_update_return()
        && rva != sites_.completion_continuation && rva != sites_.clock_store) {
        return std::nullopt;
    }
    if (thread == 0 || thread != frame_thread_) {
        if (lifecycle) {
            report_loss();
        }
        return std::nullopt;
    }
    // Reserve the final ordinal for retiring the field.
    if (observing_ || ordinal_ == std::numeric_limits<std::uint64_t>::max() - 1) {
        report_loss();
    }
    if (!allow_planning(thread)) {
        return std::nullopt;
    }

    observing_ = true;
    auto result = forward(rva, captured, read, context);
    observing_ = false;
    return allow_planning(thread) ? result : std::nullopt;
}

std::optional<CopiedSeasonFrame> FieldCaptureIngress::forward(
    std::uint32_t rva, const CopiedFieldContext& c, NativeRangeReader read, void* context) noexcept
{
    const FieldEventOrder order{frame_thread_, ++ordinal_};
    if (rva == sites_.transition_call) {
        stream_.begin_transition(order, {rva, c.r13, c.rcx}, c.rsp, read, context);
    } else if (rva == sites_.transition_return()) {
        stream_.finish_transition(order, rva, c.rsp, read, context);
    } else if (rva == sites_.selection_store || rva == sites_.clear_store || rva == sites_.completion_store) {
        stream_.begin_store(order, {rva, c.rsp, c.rax, c.rbp, c.rdi, c.r13, c.r14}, read, context);
    } else if (rva == sites_.selection_next() || rva == sites_.clear_next() || rva == sites_.completion_continuation) {
        stream_.finish_store(order, rva, c.rsp, read, context);
    } else if (rva == sites_.alternate_store) {
        stream_.alternate_store(order, {rva, c.rsp, 0, 0, c.rdi, 0, 0}, read, context);
    } else if (rva == sites_.owner_update_call) {
        stream_.begin_update(order, {rva, c.r13, c.rcx}, c.rsp, read, context);
    } else if (rva == sites_.clock_store) {
        stream_.registered_clock(order, {rva, c.rsp, c.rbp, c.rax, c.rbx, c.rdi,
            c.ymm0.value_or(std::array<std::uint8_t, native_field_time_bytes>{})}, read, context);
    } else if (rva == sites_.owner_update_return()) {
        return stream_.finish_update(order, rva, c.rsp, read, context);
    }
    return std::nullopt;
}

namespace {

std::uint64_t next_callback_lifetime() noexcept
{
    static std::atomic<std::uint64_t> next{1};
    auto value = next.load(std::memory_order_relaxed);
    while (value != 0) {
        const auto following = value == std::numeric_limits<std::uint64_t>::max() ? 0 : value + 1;
        if (next.compare_exchange_weak(value, following, std::memory_order_relaxed)) {
            return value;
        }
    }
    return 0;
}

}  // namespace

FieldObserverCallbacks::FieldObserverCallbacks(std::optional<CalendarSettings> settings,
                                               std::uint64_t image_base, std::uint64_t frame_thread,
                                               std::optional<WaterPreferences> startup_water,
                                               NativeFieldClockBuild build,
                                               const CalendarProfileSaves& saved_profiles) noexcept
    : lifetime_(next_callback_lifetime()), session_(settings, build), ingress_(session_, image_base, frame_thread),
      saved_profiles_(saved_profiles),
      active_water_(startup_water && valid_water_preferences(*startup_water) ? startup_water : std::nullopt)
{
    if (lifetime_ == 0) {
        close();
    }
}

FieldObserverCallbacks::Admission::~Admission()
{
    if (owner_) {
        owner_->admissions_.fetch_sub(1, std::memory_order_release);
    }
}

FieldObserverCallbacks::Admission FieldObserverCallbacks::admit() noexcept
{
    auto current = admissions_.load(std::memory_order_acquire);
    while (current < closed_bit - 1) {
        if (admissions_.compare_exchange_weak(current, current + 1, std::memory_order_acq_rel,
                                              std::memory_order_acquire)) {
            return Admission(this);
        }
    }
    return Admission(nullptr);
}

bool FieldObserverCallbacks::open() const noexcept
{
    return (admissions_.load(std::memory_order_acquire) & closed_bit) == 0;
}

bool FieldObserverCallbacks::claim_relay_owner() noexcept
{
    return open() && !relay_claimed_.test_and_set(std::memory_order_acq_rel) && open();
}

void FieldObserverCallbacks::report_loss() noexcept
{
    const auto admission = admit();
    if (admission) {
        ingress_.report_loss();
    }
}

void FieldObserverCallbacks::close() noexcept
{
    ingress_.report_loss();
    admissions_.fetch_or(closed_bit, std::memory_order_acq_rel);
}

bool FieldObserverCallbacks::can_reclaim(bool relay_paths_drained) const noexcept
{
    return relay_paths_drained && admissions_.load(std::memory_order_acquire) == closed_bit;
}

std::optional<CallbackSeasonFrame> FieldObserverCallbacks::observe(
    std::uint64_t thread, const CopiedFieldContext& captured, NativeRangeReader read, void* context) noexcept
{
    const auto admission = admit();
    if (!admission) {
        return std::nullopt;
    }
    auto frame = ingress_.observe(thread, captured, read, context);
    if (!frame || !open()) {
        return std::nullopt;
    }
    return CallbackSeasonFrame{std::move(*frame), lifetime_};
}

bool FieldObserverCallbacks::queue_calendar_settings(const CalendarSettings& settings)
{
    const auto admission = admit();
    if (!admission || !valid_calendar_settings(settings)) {
        return false;
    }
    const std::lock_guard lock(preferences_mutex_);
    if (!open() || !ingress_.accepting()) {
        return false;
    }
    pending_calendar_ = settings;
    return true;
}

bool FieldObserverCallbacks::queue_water_preferences(const WaterPreferences& preferences)
{
    const auto admission = admit();
    if (!admission || !valid_water_preferences(preferences)) {
        return false;
    }
    const std::lock_guard lock(preferences_mutex_);
    if (!open() || !ingress_.accepting()) {
        return false;
    }
    pending_water_ = preferences;
    return true;
}

std::optional<SeasonalFieldPlan> FieldObserverCallbacks::plan(
    std::uint64_t thread, const CallbackSeasonFrame& captured, const WaterSettings& water_settings,
    const OriginalClimateMap& original, ClimateTexelRect area, const std::optional<CopiedFieldWater>& water)
{
    const auto admission = admit();
    if (!admission || captured.lifetime_ != lifetime_
        || !ingress_.allow_planning(thread, captured.frame_.sequence)) {
        return std::nullopt;
    }
    auto frame = captured.frame_;
    if (water) {
        if (water->observer_lifetime != lifetime_ || water->selection != frame.selection
            || water->sequence != frame.sequence) {
            return std::nullopt;
        }
        frame.water = water->sites;
        frame.contacts = water->contacts;
        frame.upstream_feeds = water->upstream_feeds;
    }
    const auto field = session_.qualify_frame(frame);
    if (!field) {
        return std::nullopt;
    }
    std::optional<CalendarSettings> edit;
    {
        // Only a qualified frame may consume an edit. A contended lock leaves it queued.
        const std::unique_lock lock(preferences_mutex_, std::try_to_lock);
        if (lock) {
            edit = std::exchange(pending_calendar_, std::nullopt);
            if (pending_water_) {
                active_water_ = std::exchange(pending_water_, std::nullopt);
            }
        }
    }
    if (edit) {
        session_.update_calendar_settings(*edit);
    }
    if (const auto saved = saved_profiles_.try_read_after(saved_calendar_revision_)) {
        session_.update_calendar_settings(saved->settings);
        saved_calendar_revision_ = saved->revision;
    }
    std::optional<WaterSettings> override_water;
    if (active_water_) {
        override_water.emplace(WaterSettings{active_water_->fixed_ice,
            active_water_->fixed_level_offset.value_or(0.0), water_settings.thaw_opening});
    }
    const auto& effective_water = override_water ? *override_water : water_settings;
    auto planned = session_.plan_qualified(frame, *field, effective_water, original, area);
    return open() && ingress_.allow_planning(thread, frame.sequence) ? std::move(planned) : std::nullopt;
}

std::optional<ThawOpeningBoundary> ThawOpeningBoundary::prepare(
    const MarkedThawOpening& mark, const WaterChangeRequest& request)
{
    if (!valid_water_request(request) || request.body != mark.body() || request.field != mark.field()
        || request.target.level_offset != mark.level_offset() || request.target.opening != mark.circle()) {
        return std::nullopt;
    }

    ThawOpeningBoundary boundary{mark, request};
    const double radius = mark.circle().radius;
    const double step = 2.0 * std::numbers::pi / static_cast<double>(boundary.offsets_.size());
    for (std::size_t i = 0; i < boundary.offsets_.size(); ++i) {
        const double angle = static_cast<double>(i) * step;
        boundary.offsets_[i] = {radius * std::cos(angle), radius * std::sin(angle)};
    }
    return boundary;
}

bool ThawOpeningBoundary::matches(const WaterChangeRequest& request) const noexcept
{
    return request.body == mark_.body() && request.field == mark_.field()
        && request.revision == revision_ && request.target.ice == ice_
        && request.target.level_offset == mark_.level_offset() && request.target.opening == mark_.circle();
}

std::optional<ThawPatchGeometry> ThawOpeningBoundary::partition(const WaterFootprint& cell) const
{
    const auto opening = mark_.circle();
    if (cell.body != mark_.body() || cell.level_offset != mark_.level_offset()
        || !cell_contains_opening(cell.boundary, opening)) {
        return std::nullopt;
    }

    std::vector<ThawBoundaryOffset> shore;
    shore.reserve(cell.boundary.size());
    for (const auto& point : cell.boundary) {
        shore.push_back({point.world_x - opening.world_x, point.world_z - opening.world_z});
    }
    const auto winding = cross_xz(shore[0], shore[1]);
    if (!std::isfinite(winding) || winding == 0.0) {
        return std::nullopt;
    }
    if (winding < 0.0) {
        std::ranges::reverse(shore);
    }

    auto rays = offsets_;
    for (auto& ray : rays) {
        ray.x /= opening.radius;
        ray.z /= opening.radius;
    }
    ThawPatchGeometry geometry;
    const auto center = offsets_.size();
    const auto first_exit = center + 1;
    geometry.vertices.reserve(first_exit + rays.size() + shore.size());
    geometry.vertices.assign(offsets_.begin(), offsets_.end());
    geometry.vertices.push_back({0.0, 0.0});
    std::vector<std::size_t> exit_edges;
    exit_edges.reserve(rays.size());
    for (const auto& ray : rays) {
        const auto exit = shoreline_exit(shore, ray);
        if (!exit) {
            return std::nullopt;
        }
        geometry.vertices.push_back(exit->point);
        exit_edges.push_back(exit->edge_start);
    }

    geometry.open_water.reserve(rays.size());
    geometry.walkable_ice.reserve(2 * rays.size() + shore.size());
    for (std::size_t i = 0; i < rays.size(); ++i) {
        const auto next = (i + 1) % rays.size();
        geometry.open_water.push_back({center, i, next});

        // Each wedge is convex after cutting off the open-water triangle.
        // Fan from the inner point, preserving the original shoreline bends.
        auto edge_start = first_exit + i;
        for (std::size_t corner = exit_edges[i]; corner != exit_edges[next];) {
            corner = (corner + 1) % shore.size();
            const auto& vertex = shore[corner];
            if (ray_side(rays[next], vertex) < 0.0) {
                const auto index = geometry.vertices.size();
                geometry.vertices.push_back(vertex);
                geometry.walkable_ice.push_back({i, edge_start, index});
                edge_start = index;
            }
        }
        geometry.walkable_ice.push_back({i, edge_start, first_exit + next});
        geometry.walkable_ice.push_back({i, first_exit + next, next});
    }

    for (const auto& triangle : geometry.walkable_ice) {
        const auto a = geometry.vertices[triangle[0]];
        const auto b = geometry.vertices[triangle[1]];
        const auto c = geometry.vertices[triangle[2]];
        const auto area = cross_xz({b.x - a.x, b.z - a.z}, {c.x - a.x, c.z - a.z});
        if (!std::isfinite(area) || area <= 0.0) {
            return std::nullopt;
        }
    }
    return geometry;
}

bool all_water_parts_prepared(const WaterChangeRequest& request,
                              const PreparedWaterParts& parts) noexcept
{
    const auto& boundary = parts.surface_boundary;
    if (boundary != parts.collision_boundary
        || (request.target.opening ? !boundary || !boundary->matches(request) : bool(boundary))) {
        return false;
    }
    return valid_water_request(request)
        && parts.surface == request && parts.fluid == request && parts.collision == request
        && parts.queries == request && parts.navigation == request && parts.effects == request;
}

std::optional<std::vector<WaterLevelChange>> prepare_water_level_batch(
    const WaterLevelReach& reach, std::span<const WaterLevelMember> members)
{
    if (!is_qualified_native_field(reach.field) || reach.revision == 0
        || reach.complete_members.empty() || reach.complete_members.size() != members.size()) {
        return std::nullopt;
    }

    std::map<WaterBodyKey, const WaterLevelMember*> by_body;
    for (const auto& body : reach.complete_members) {
        if (!by_body.try_emplace(water_body_key(body), nullptr).second) {
            return std::nullopt;
        }
    }

    const auto field = reach.field.before.identity;
    const auto offset = members.front().desired.target.level_offset;
    bool height_changes = false;
    for (const auto& member : members) {
        const auto& committed = member.committed;
        const auto& desired = member.desired;
        const auto kind = member.kind;
        const auto match = by_body.find(water_body_key(committed.body));
        const auto cover = fixed_water_cover(kind, desired.target.ice);
        if (match == by_body.end() || match->second
            || !valid_water_request(committed) || !valid_water_request(desired)
            || committed.field != field || desired.field != field || desired.body != committed.body
            || committed.revision > reach.revision || desired.revision != reach.revision
            || desired.target.level_offset != offset || cover != desired.target.ice
            || (kind == WaterKind::sea
                && (committed.target != WaterTarget{IceCover::open, 0.0} || offset != 0.0))) {
            return std::nullopt;
        }

        height_changes = height_changes || committed.target.level_offset != offset;
        match->second = &member;
    }
    if (!height_changes) {
        return std::vector<WaterLevelChange>{};
    }

    // Equal counts and unique matches leave one member at every map entry.
    std::vector<WaterLevelChange> batch;
    batch.reserve(members.size());
    for (const auto& entry : by_body) {
        const auto& member = *entry.second;
        if (member.committed.target != member.desired.target
            && (member.committed.revision == reach.revision
                || !all_water_parts_prepared(member.desired, member.parts))) {
            return std::nullopt;
        }
        batch.push_back({member.committed, member.desired});
    }
    return batch;
}

bool revalidate_water_level_batch(
    std::span<const WaterLevelChange> prepared, const WaterLevelReach& current_reach,
    std::span<const WaterLevelMember> current_members)
{
    if (prepared.empty()) {
        return false;
    }
    const auto current = prepare_water_level_batch(current_reach, current_members);
    return current && std::ranges::equal(prepared, *current);
}

}  // namespace pywel
