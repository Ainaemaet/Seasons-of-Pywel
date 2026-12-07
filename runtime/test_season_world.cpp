#include "water_diagnostic.hpp"
#include "calendar_profile.hpp"
#include "climate_grid.hpp"
#include "native_water_source.hpp"
#include "season_world.hpp"
#include "water_profile.hpp"

#ifdef _WIN32
#include "bootstrap_windows.hpp"
#include "field_context_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <semaphore>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {

using namespace pywel;

void require(bool pass, const char* message)
{
    if (!pass) {
        throw std::runtime_error(message);
    }
}

std::vector<std::uint8_t> load_baseline(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    require(input && input.tellg() == static_cast<std::streamoff>(climate_dds_bytes), "wrong climate fixture size");
    std::vector<std::uint8_t> bytes(climate_dds_bytes);
    input.seekg(0);
    require(static_cast<bool>(input.read(reinterpret_cast<char*>(bytes.data()),
                                         static_cast<std::streamsize>(bytes.size()))), "could not read climate fixture");
    return bytes;
}

template<class T, std::size_t N>
void put(std::array<std::uint8_t, N>& bytes, std::size_t offset, const T& value)
{
    require(offset <= N && sizeof(T) <= N - offset, "invalid fixture offset");
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}


struct CorrectionGateFixture {
    static constexpr std::uint64_t movement_address = 0x710000;
    static constexpr std::uint64_t context_address = 0x720000;
    static constexpr std::uint64_t status_address = 0x730000;
    static constexpr std::uint64_t physics_address = 0x740000;
    std::array<std::uint8_t, 0x13d> movement{};
    std::array<std::uint8_t, 0x148> context{};
    std::array<std::uint8_t, 0xf91> status{};
    std::array<std::uint8_t, 0x459> physics{};

    CorrectionGateFixture()
    {
        put(movement, 0x60, context_address);
        put(context, 0xd8, status_address);
        put(context, 0x140, physics_address);
        status[0x160] = 1;
        physics[0x2ee] = 2;
    }

    NativeWaterCorrectionGateCopy copy() const
    {
        return {0x98cb5e, movement_address, 1, {movement_address, movement}, {context_address, context},
                {status_address, status}, {physics_address, physics}};
    }
};

void verify_native_water_correction_gate()
{
    CorrectionGateFixture fixture;
    auto& [movement, context, status, physics] = fixture;
    auto copy = fixture.copy();
    copy.movement.bytes = std::span{movement}.first(0x68);
    require(match_native_water_correction_gate(copy) == true, "the cached correction gate was refused");
    copy.returned_al = 0;
    require(!match_native_water_correction_gate(copy), "a conflicting native result was admitted");
    for (auto* gate : {&status[0x158], &physics[0x458]}) {
        *gate = 1;
        require(match_native_water_correction_gate(copy) == false, "a blocked correction was not distinguished");
        *gate = 0;
    }
    physics[0x2ee] = 0;
    require(match_native_water_correction_gate(copy) == false, "zero physics mode did not block correction");
    physics[0x2ee] = 2;
    copy.returned_al = 1;
    status[0x160] = 0;
    require(!match_native_water_correction_gate(copy), "stale cache admitted without the rebuilt record");
    status[0x160] = 1;
    status[0xf90] = 1;
    require(!match_native_water_correction_gate(copy), "early refusal was accepted as a cached read");
    put(status, 0xf70, UINT32_MAX);
    require(match_native_water_correction_gate(copy) == true, "native early gate ignored its sentinel");
    put(context, 0x140, fixture.physics_address + 1);
    require(!match_native_water_correction_gate(copy), "unrelated physics snapshot was admitted");
    put(context, 0x140, fixture.physics_address);
    copy.predicate_return_rva = 0x7f39c1;
    require(!match_native_water_correction_gate(copy), "an animation consumer was admitted as position correction");
}
void verify_native_water_correction_hit(const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
                                        const NativePhysicsWorldCopy& world, const NativeWaterSurfaceHitCopy& surface,
                                        const ObservedWaterSurfaceHit& expected)
{
    const auto image = token.token.attachment.image_base;
    constexpr std::uint64_t session_address = 0x760000;
    constexpr std::uint64_t owner_address = 0x770000;
    std::array<std::uint8_t, 1> enabled{1};
    std::array<std::uint8_t, 8> session_slot{};
    std::array<std::uint8_t, 0xe0> session{};
    std::array<std::uint8_t, 0x18> owner{};
    put(session_slot, 0, session_address);
    put(session, 0xd8, owner_address);
    put(owner, 0x10, surface.query_receiver);
    CorrectionGateFixture gate;
    auto hit = surface;
    hit.query_return_rva = 0x98ccf4;
    hit.converter_return_rva = 0x3cfbce0;
    hit.classification_return_rva = 0x98cd1b;
    NativeWaterCorrectionHitCopy copy{
        gate.copy(), hit, {image + 0x7109c48, enabled}, {image + 0x71c0100, session_slot},
        {session_address, session}, {owner_address, owner}
    };
    const auto match = [&] { return match_native_water_correction_hit(token, active, copy, world); };
    for (const auto classification : {0x38u, 0x39u}) {
        copy.hit.classification = classification;
        const auto result = match();
        require(result && result->body == expected.body && result->handle == expected.handle
                && result->top_shape == expected.top_shape && result->world_position == expected.world_position,
                "a correction hit did not resolve the active body and converted position");
    }
    const auto reject = [&](auto alter, const char* failure) {
        const auto before = copy;
        alter(copy);
        require(!match(), failure);
        copy = before;
    };
    require(!match_native_water_surface_hit(token, active, copy.hit, world),
            "a correction hit was accepted as the class-8 fallback");
    reject([&](auto& c) { c.hit = surface; }, "the class-8 fallback was accepted as a correction hit");
    reject([](auto& c) { c.hit.classification = 8; }, "wrong correction hit class admitted");
    reject([&](auto& c) { c.hit.converter_return_rva = surface.converter_return_rva; },
           "the fallback converter caller was accepted for position correction");
    reject([](auto& c) { ++c.hit.classification_receiver; }, "another classification receiver admitted");
    reject([](auto& c) { ++c.session_slot.address; }, "another session slot admitted");
    reject([](auto& c) { ++c.query_owner.address; }, "an unrelated query owner admitted");
    reject([](auto& c) { ++c.hit.returned_body; }, "an unrelated body admitted");
    require(copy.hit.body_resolution.has_value(), "correction replay requires an indirect hit fixture");
    reject([](auto& c) { ++c.hit.body_resolution->handle; }, "stale handle admitted");
    enabled[0] = 0;
    require(!match(), "a disabled correction route admitted");
    enabled[0] = 1;
    gate.movement[0x13c] = 5;
    require(!match(), "unsupported correction movement type admitted");
    gate.movement[0x13c] = 4;
    gate.physics[0x458] = 1;
    copy.gate.returned_al = 0;
    require(!match(), "a blocked cached correction admitted");
}

void verify_native_selected_actor_reader(std::uint64_t image, const NativeSelectedPlayerCopy& player)
{
    constexpr std::uint64_t stack = 0xa83000;
    constexpr std::uint64_t guard = stack + 0xf8;
    std::array<std::uint8_t, 0x31> guards{};
    std::array<std::uint8_t, 0xa8> actor{};
    std::ranges::copy(player.actor.bytes.first(actor.size()), actor.begin());
    put(guards, 0, image + 0x5900468);
    put(guards, 8, player.actor.address);
    guards[0x10] = 1;
    put(guards, 0x20, image + 0x5900448);
    put(guards, 0x28, player.actor.address);
    guards[0x30] = 1;

    struct Reader {
        CopiedNativeBytes guards;
        CopiedNativeBytes actor;
        unsigned calls = 0;
        bool short_actor_read = false;

        static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> destination) noexcept
        {
            auto& reader = *static_cast<Reader*>(context);
            ++reader.calls;
            const auto& range = address == reader.guards.address ? reader.guards : reader.actor;
            if (range.address != address || range.bytes.size() != destination.size()) {
                return 0;
            }
            const auto count = destination.size() - (reader.short_actor_read && address == reader.actor.address);
            std::memcpy(destination.data(), range.bytes.data(), count);
            return count;
        }
    } reader{{guard, guards}, {player.actor.address, actor}};

    const NativeSelectedActorGuardCall call{0x5e21b6, stack, player.actor.address, player.selected_user.address, guard};
    constexpr NativeSelectedActorGuardReturn result{0x5e21bb, stack, guard};
    NativeSelectedActorTrace trace;
    const auto finish = [&](NativeSelectedActorGuardReturn event) {
        return trace.finish(image, event, Reader::read, &reader);
    };
    require(trace.begin(call), "selected actor trace refused the native call");
    const auto selected = finish(result);
    require(selected && selected->actor == call.actor && selected->selected_user == call.selected_user
                && reader.calls == 2 && !finish(result), "guarded selection did not use exactly two bounded reads");
    const auto reject_return = [&](auto alter) {
        auto changed = result;
        alter(changed);
        reader.calls = 0;
        require(trace.begin(call) && !finish(changed) && !finish(result) && reader.calls == 0,
                "unmatched actor guard return read native ranges or survived its invocation");
    };
    reject_return([](auto& event) { ++event.rva; });
    reject_return([](auto& event) { ++event.stack; });
    reject_return([](auto& event) { ++event.returned_guard; });

    auto wrong_call = call;
    ++wrong_call.guard_argument;
    require(!trace.begin(wrong_call), "selected actor trace admitted a guard outside the native frame");
    require(trace.begin(call) && !trace.begin(call) && !finish(result), "reentrant guard reused its earlier call");
    require(trace.begin(call), "selected actor trace did not recover from reentry");
    trace.report_loss();
    require(!finish(result), "selected actor trace read after losing its call");

    reader.calls = 0;
    guards[0x10] = 0;
    require(trace.begin(call) && !finish(result) && reader.calls == 1, "failed main guard permitted an actor read");
    guards[0x10] = 1;
    put(guards, 0x28, call.actor + 8);
    require(trace.begin(call) && !finish(result) && reader.calls == 2, "lookup guard retained a different actor");
    put(guards, 0x28, call.actor);

    put(actor, 0xa0, call.selected_user + 8);
    require(trace.begin(call) && !finish(result), "actor user changed after the game selection check");
    put(actor, 0xa0, call.selected_user);
    actor[0x94] = 0;
    require(trace.begin(call) && !finish(result), "inactive actor passed guarded selection");
    actor[0x94] = 1;
    reader.short_actor_read = true;
    require(trace.begin(call) && !finish(result), "partial guarded actor read was accepted");
}

void verify_native_water_support(const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
                                 const NativePhysicsWorldCopy& world, const NativeWaterSurfaceHitCopy& surface,
                                 const ObservedWaterSurfaceHit& expected, const NativeSelectedPlayerCopy& player)
{
    const auto image = token.token.attachment.image_base;
    constexpr std::uint64_t physics_address = 0x800000;
    constexpr std::uint64_t controller_address = 0x810000;
    constexpr std::uint64_t result_view_address = 0x820000;
    constexpr std::uint64_t result_array_address = 0x830000;
    constexpr std::uint64_t contact_address = 0x840000;
    constexpr std::uint64_t support_address = 0x850000;
    constexpr std::uint32_t subkey = 0x21700a;
    constexpr std::uint64_t object = 0x860000;
    std::array<std::uint8_t, 0x459> physics{};
    std::array<std::uint8_t, 0x10> controller{};
    std::array<std::uint8_t, 8> query_slot{};
    std::array<std::uint8_t, 0x10> result_view{};
    std::array<std::uint8_t, 0xc> result_array{};
    std::array<std::uint8_t, 0x90> contact{};
    std::array<std::uint8_t, 0x1d4> support{};
    std::array<std::uint8_t, 0xa0> raw{};
    std::array<std::uint8_t, 0x58> converted{};
    std::ranges::copy(surface.raw_hit.bytes, raw.begin());
    std::ranges::copy(surface.converted_hit.bytes, converted.begin());
    put(raw, 0x70, subkey);
    put(converted, 0x48, subkey);
    put(converted, 0x50, object);
    put(physics, 0, image + 0x608bd18);
    put(physics, 0x10, std::uint32_t{1});
    put(physics, 0x1b0, controller_address);
    put(physics, 0x2c0, support_address);
    physics[0x458] = 1;
    put(controller, 0, image + 0x5a9ae70);
    put(controller, 8, surface.query_receiver);
    put(query_slot, 0, surface.query_receiver);
    put(result_view, 0, result_array_address);
    put(result_array, 0, surface.converted_hit.address - std::uint64_t{0x58});
    put(result_array, 8, std::uint32_t{2});
    put(contact, 0x68, expected.world_position);
    put(contact, 0x78, surface.body_key);
    put(contact, 0x80, subkey);
    put(contact, 0x88, object);
    put(support, 0, image + 0x60cd660);
    put(support, 8, std::uint64_t{0xffffffff});
    put(support, 0x10, std::uint64_t{1});
    put(support, 0x1c0, surface.body_key);
    put(support, 0x1d0, subkey);
    auto hit = surface;
    hit.query_return_rva = 0x1311a2a;
    hit.converter_return_rva = 0x3cfca3b;
    hit.classification_return_rva = 0x1311bf8;
    hit.query_output = result_view_address;
    hit.raw_hit.bytes = raw;
    hit.converted_hit.bytes = converted;
    NativeWaterSupportCopy copy{
        0x398809d, 0x1311831, 0x397f112, 0x397f9c1, 0x397f9d1, controller_address, physics_address,
        contact_address, contact_address, hit, {physics_address, physics}, {controller_address, controller},
        {image + 0x70dd0f8, query_slot}, {result_view_address, result_view}, {result_array_address, result_array},
        {contact_address, contact}, {support_address, support}
    };
    const auto match = [&] { return match_native_water_support(token, active, copy, world); };
    const auto result = match();
    require(result && result->hit.body == expected.body && result->hit.handle == expected.handle
            && result->hit.top_shape == expected.top_shape && result->hit.world_position == expected.world_position
            && result->physics == physics_address && result->subkey == subkey,
            "a complete native support publication did not identify the active body");
    constexpr std::uint64_t scheduler_address = 0x870000;
    constexpr std::uint64_t actor_slot = 0x880008;
    constexpr std::uint64_t component_address = 0x890000;
    constexpr std::uint64_t owner_address = 0x8a0000;
    constexpr std::uint64_t root_address = 0x8b0000;
    constexpr std::uint64_t movement_address = 0x8c0000;
    std::array<std::uint8_t, 0x2a4> scheduler{};
    std::array<std::uint8_t, 8> scheduled_actor{};
    std::array<std::uint8_t, 0x1a8> component{};
    std::array<std::uint8_t, 0x10> owner{};
    std::array<std::uint8_t, 0x148> root{};
    std::array<std::uint8_t, 0x70> movement{};
    std::array<std::uint8_t, 0xa8> actor{};
    std::memcpy(actor.data(), player.actor.bytes.data(), actor.size());
    put(actor, 0x68, component_address);
    put(scheduler, 0x298, actor_slot - std::uint64_t{8});
    put(scheduler, 0x2a0, std::uint32_t{2});
    put(scheduled_actor, 0, player.actor.address);
    put(component, 0x1a0, owner_address);
    put(owner, 8, player.actor.address);
    put(component, 0x40, root_address);
    put(root, 0, image + 0x59459f0);
    put(root, 0xc8, movement_address);
    put(movement, 0x68, player.actor.address);
    put(movement, 0x60, root_address);
    put(root, 0x140, physics_address);
    constexpr std::uint64_t update_invocation = 31;
    constexpr std::uint64_t publication_sequence = 2;
    NativePlayerWaterSupportCopy player_copy{
        update_invocation, publication_sequence, 0x99947b, 0xb08789, 0x9667c0, 0x3983475, 0x397b01c,
        scheduler_address, owner_address, movement_address, physics_address,
        player, {scheduler_address, scheduler}, {actor_slot, scheduled_actor},
        {component_address, component}, {owner_address, owner}, {root_address, root},
        {movement_address, movement}, copy
    };
    player_copy.player.actor.bytes = actor;
    const auto match_player = [&](const NativePlayerWaterSupportCopy& candidate) {
        return match_native_player_water_support(token, active, candidate, world);
    };
    const auto observed = match_player(player_copy);
    require(observed && observed->actor == player.actor.address && observed->support.physics == physics_address
            && observed->support.hit.body == expected.body, "selected player support was refused");
    const auto reject_player = [&](auto alter, const char* failure) {
        auto changed = player_copy;
        alter(changed);
        require(!match_player(changed), failure);
    };
    reject_player([](auto& c) { ++c.scheduled_actor.address; }, "an unaligned actor list entry admitted");
    reject_player([](auto& c) { ++c.player.selected_user.address; }, "an unselected actor admitted");
    reject_player([](auto& c) { ++c.physics_receiver; }, "another actor's physics admitted");
    reject_player([](auto& c) { ++c.substep_return_rva; }, "another physics substep admitted");
    reject_player([](auto& c) { c.publication_sequence = 0; }, "unsequenced physical publication admitted");

    auto completed_physics = physics;
    auto completed_support = support;
    auto completed_actor = actor;
    std::array<std::uint8_t, 0xd8> completed_user{};
    std::ranges::copy(player.selected_user.bytes.first(completed_user.size()), completed_user.begin());
    auto completed_player = player_copy.player;
    completed_player.actor.bytes = completed_actor;
    completed_player.selected_user.bytes = completed_user;
    auto completed_component = component;
    auto completed_root = root;
    auto completed_movement = movement;
    const NativeWaterMovementPhysicsCopy completed_movement_chain{
        {component_address, completed_component}, {root_address, completed_root},
        {movement_address, completed_movement}
    };
    NativeWaterSupportCompletionCopy completion{
        update_invocation, publication_sequence, 0x9667c0, physics_address,
        {physics_address, completed_physics}, {support_address, completed_support}, completed_movement_chain,
        completed_player
    };
    std::optional<BoundNativeWaterToken> current = token;
    const auto completed = [&] {
        return matches_completed_native_player_water_support(*observed, completion, current, active, world);
    };
    require(completed(), "the last physical publication survived the completed update but was refused");
    put(completed_actor, 0x68, component_address + 0x1000);
    require(!completed(), "the old actor component still admitted physics completion");
    put(completed_actor, 0x68, component_address);
    put(completed_root, 0xc8, movement_address + 0x1000);
    require(!completed(), "a new actor movement still admitted the old physics completion");
    put(completed_root, 0xc8, movement_address);
    put(completed_movement, 0x60, root_address + 0x1000);
    require(!completed(), "a different movement context admitted completion");
    put(completed_movement, 0x60, root_address);
    put(completed_root, 0, image + 0x59459f8);
    require(!completed(), "an unknown actor root type admitted completion");
    put(completed_root, 0, image + 0x59459f0);
    put(completed_root, 0x140, physics_address + 0x1000);
    require(!completed(), "a retargeted movement context still admitted old physics");
    put(completed_root, 0x140, physics_address);
    put(completed_physics, 0x10, std::uint32_t{0});
    require(!completed(), "an unreferenced physics object was accepted");
    put(completed_physics, 0x10, std::uint32_t{1});
    completion.return_rva = support_physics_return_capture;
    require(completed(), "the post-LEA return capture was refused");
    completion.return_rva = support_physics_update_return;
    completed_actor[0x94] = 0;
    require(!completed(), "the inactive former player was still accepted");
    completed_actor[0x94] = actor[0x94];
    completion.player.actor.address += 0x100;
    put(completed_user, 0xd0, completion.player.actor.address);
    require(!completed(), "a new main actor inherited the old actor's support publication");
    completion.player.actor.address = completed_player.actor.address;
    put(completed_user, 0xd0, completed_player.actor.address);
    std::array<std::uint8_t, 0x60> other_manager{};
    std::ranges::copy(player.actor_manager.bytes.first(other_manager.size()), other_manager.begin());
    completion.player.actor_manager.bytes = other_manager;
    completion.player.selected_user.address += 0x100;
    put(other_manager, 0x58, completion.player.selected_user.address);
    put(completed_actor, 0xa0, completion.player.selected_user.address);
    require(!completed(), "a different selected user inherited the prior user's support publication");
    completion.player = completed_player;
    put(completed_actor, 0xa0, completed_player.selected_user.address);
    require(completed(), "restoring the original selection did not restore the qualified completion");
    ++completion.last_publication_sequence;
    require(!completed(), "a later support reset or overwrite was ignored");
    --completion.last_publication_sequence;
    completion.return_rva = 0x398347b;
    require(!completed(), "the end of the substep loop was accepted as update completion");
    completion.return_rva = 0x9667c0;
    ++completion.update_invocation;
    require(!completed(), "completion from another physics update was accepted");
    --completion.update_invocation;
    current.reset();
    require(!completed(), "an unavailable or retired source was accepted");
    current = token;
    ++current->token.attachment.source.scene_generation;
    require(!completed(), "a recycled Scene lifetime was accepted");
    current = token;
    ++current->token.attachment.generation;
    require(!completed(), "a recycled attachment lifetime was accepted");
    current = token;
    ++current->world_generation;
    require(!completed(), "a recycled world lifetime was accepted");
    current = token;
    put(completed_support, 0, image + 0x56abc00);
    require(!completed(), "a different support record type was accepted at completion");
    put(completed_support, 0, image + 0x60cd660);
    put(completed_support, 0x10, std::uint64_t{0});
    require(!completed(), "a released support record was accepted at completion");
    put(completed_support, 0x10, std::uint64_t{1});
    put(completed_support, 0x1c0, UINT64_MAX);
    require(!completed(), "a cleared final key was accepted");
    put(completed_support, 0x1c0, surface.body_key);
    put(completed_support, 0x1d0, subkey + 1);
    require(!completed(), "a different final subkey was accepted");
    put(completed_support, 0x1d0, subkey);
    put(completed_physics, 0x2c0, support_address + 8);
    require(!completed(), "a replaced support record was accepted");
    put(completed_physics, 0x2c0, support_address);
    completed_physics[0x458] = 0;
    require(!completed(), "an inactive support flag was accepted at completion");
    completed_physics[0x458] = 1;
    std::array<std::uint8_t, 0x8d> later_body{};
    std::ranges::copy(active.body.bytes.first(later_body.size()), later_body.begin());
    auto later_active = active;
    later_active.body.bytes = later_body;
    put(later_body, 0x78, surface.returned_top_shape + 8);
    require(!matches_completed_native_player_water_support(*observed, completion, current, later_active, world),
            "a changed final top shape was accepted");
    put(later_body, 0x78, surface.returned_top_shape);
    put(later_body, 0x50, expected.handle ^ 0x01000000u);
    require(!matches_completed_native_player_water_support(*observed, completion, current, later_active, world),
            "a recycled final body handle was accepted");

    NativeWaterSupportTrace trace;
    constexpr NativeWaterPhysicsBoundary call{0x9667bb, 0xa10000, physics_address};
    constexpr NativeWaterPhysicsBoundary after{support_physics_return_capture, call.stack, physics_address};
    constexpr NativeWaterPublisherEntry primary{{0x397f710, call.stack - 0x100, physics_address},
                                               0x397f112, contact_address};
    const NativeWaterSupportStores stores{
        {{0x397f9c4, primary.entry.stack - 0x58, physics_address},
         contact_address, support_address + 0x1c0, surface.body_key},
        {{0x397f9d7, primary.entry.stack - 0x58, physics_address},
         contact_address, support_address, subkey},
    };
    const auto finish = [&](NativeWaterPhysicsBoundary boundary) {
        return trace.complete(boundary, {physics_address, completed_physics}, {support_address, completed_support},
                              completed_movement_chain,
                              completion.player, current, active, world);
    };
    constexpr NativeWaterMovementCall movement_call{0xb08784, call.stack + 0x1a0, owner_address};
    const NativeWaterPrimaryKeyRead key_read{
        0xb02762, 0xb08795, movement_call.stack - 0x80, owner_address, physics_address,
        support_address, surface.body_key
    };
    const auto start_with_support = [&] {
        require(trace.movement_call(movement_call), "trace refused the verified movement caller");
        require(trace.begin(call), "physics trace did not admit the verified update call");
        const auto stamp = trace.publisher(primary);
        require(stamp && stamp->sequence == 1 && trace.observe(*stamp, token, active, player_copy, stores, world),
                "physics trace failed to collect its first support publication");
        return *stamp;
    };

    const auto reject_store = [&](auto alter, const char* failure) {
        require(trace.begin(call), "physics trace did not recover before a new store check");
        const auto stamp = trace.publisher(primary);
        auto invalid_stores = stores;
        alter(invalid_stores);
        require(stamp && !trace.observe(*stamp, token, active, player_copy, invalid_stores, world)
                      && !trace.observe(*stamp, token, active, player_copy, stores, world) && !finish(after),
                failure);
    };
    reject_store([](auto& result) { result.key.boundary.rva = 0x397f9c1; }, "pre-store key was accepted");
    reject_store([](auto& result) { result.subkey.boundary.rva = 0x397fa62; }, "shared branch tail proved a subkey store");
    reject_store([](auto& result) { result.subkey.boundary.stack -= 8; }, "other publisher frame supplied a subkey");
    reject_store([](auto& result) { ++result.key.boundary.physics; }, "other physics receiver supplied the key");
    reject_store([](auto& result) { ++result.subkey.packet; }, "other packet supplied a subkey");
    reject_store([](auto& result) { ++result.key.record_register; }, "other record received the key");
    reject_store([](auto& result) { ++result.subkey.record_register; }, "other record received the subkey");
    reject_store([](auto& result) { ++result.key.value; }, "stored key disagreed with the selected hit");
    reject_store([](auto& result) { ++result.subkey.value; }, "stored subkey disagreed with the selected hit");

    const auto start_publisher = [&] {
        require(trace.movement_call(movement_call) && trace.begin(call),
                "trace could not start the native publisher capture");
        const auto stamp = trace.publisher(primary);
        require(stamp.has_value(), "trace could not enter the positive publisher");
        return *stamp;
    };
    start_publisher();
    require(!trace.capture_subkey(stores.subkey) && !trace.capture_key(stores.key) && !finish(after),
            "a subkey observation without a positive key kept its publisher active");
    const auto store_stamp = start_publisher();
    require(trace.capture_key(stores.key), "trace did not latch the actual primary store");
    const auto paired = trace.capture_subkey(stores.subkey);
    require(paired && paired->subkey.value == subkey
                && trace.observe(store_stamp, token, active, player_copy, *paired, world)
                && !trace.capture_subkey(stores.subkey) && finish(after),
            "the paired native stores did not yield completed support");

    start_publisher();
    auto crossed_subkey = stores.subkey;
    ++crossed_subkey.record_register;
    require(trace.capture_key(stores.key) && !trace.capture_subkey(crossed_subkey) && !finish(after),
            "a different record supplied the observed subkey");
    start_publisher();
    auto reset_publication = primary;
    reset_publication.caller_return_rva = 0x3977d55;
    require(trace.capture_key(stores.key) && !trace.publisher(reset_publication)
                && !trace.capture_subkey(stores.subkey) && !finish(after),
            "a reset publisher reused an older key");
    start_publisher();
    auto invalid_subkey = stores.subkey;
    invalid_subkey.value = std::uint64_t{UINT32_MAX} + 1;
    require(trace.capture_key(stores.key) && !trace.capture_subkey(invalid_subkey) && !finish(after),
            "an invalid EAX value completed support");

    constexpr std::uint64_t lock = 0xab5000;
    auto guarded_actor = actor;
    put(guarded_actor, 8, lock);
    const NativeWaterMovementGuardReturn movement_guard{
        support_movement_guard_return, call.stack, movement_address,
        movement_address + 0x68, call.stack + 0x1b0, physics_address
    };
    struct GuardedMovement {
        std::array<std::uint64_t, 4> slots;
        std::array<std::uint64_t, 4> values;
        CopiedNativeBytes actor;
        unsigned reads = 0;
    } guarded{
        {call.stack + 0x198, movement_guard.actor_slot, movement_guard.guard, component_address + 0x1a0},
        {image + support_movement_return, player.actor.address, lock, owner_address},
        {player.actor.address, std::span(guarded_actor).first(0x70)}
    };
    const auto read_guarded = [](void* context, std::uint64_t address,
                                 std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& state = *static_cast<GuardedMovement*>(context);
        ++state.reads;
        if (address == state.actor.address && out.size() == state.actor.bytes.size()) {
            std::ranges::copy(state.actor.bytes, out.begin());
            return out.size();
        }
        const auto slot = std::ranges::find(state.slots, address);
        if (slot == state.slots.end() || out.size() != sizeof(std::uint64_t)) {
            return 0;
        }
        const auto index = static_cast<std::size_t>(slot - state.slots.begin());
        std::memcpy(out.data(), &state.values[index], out.size());
        return out.size();
    };
    const auto copy_movement_guard = [&](NativeWaterMovementGuardReturn event) {
        return trace.capture_movement_actor(event, image, read_guarded, &guarded);
    };
    require(!copy_movement_guard(movement_guard) && guarded.reads == 0,
            "the movement guard was read without a scheduled movement call");
    require(trace.movement_call(movement_call) && copy_movement_guard(movement_guard) && guarded.reads == 5
                && trace.begin(call), "guarded movement actor did not bind its native physics receiver");
    const auto guarded_stamp = trace.publisher(primary);
    require(guarded_stamp && trace.observe(*guarded_stamp, token, active, player_copy, stores, world),
            "guarded movement owner did not admit its matching support");
    const auto guarded_support = finish(after);
    require(guarded_support && guarded_support->movement_actor_verified,
            "completed support lost the same-invocation movement actor");
    auto wrong_guard = movement_guard;
    ++wrong_guard.guard;
    require(trace.movement_call(movement_call) && !copy_movement_guard(wrong_guard) && guarded.reads == 5,
            "an unrelated guard caused native reads");
    ++guarded.values[2];
    require(trace.movement_call(movement_call) && !copy_movement_guard(movement_guard) && guarded.reads == 9,
            "the wrong actor lock allowed the movement component read");
    --guarded.values[2];
    auto wrong_physics = call;
    ++wrong_physics.physics;
    require(trace.movement_call(movement_call) && copy_movement_guard(movement_guard)
                && !trace.begin(wrong_physics), "a different physics update inherited a guarded actor");

    const auto first_stamp = start_with_support();
    const auto traced = finish(after);
    require(traced && traced->update_invocation == first_stamp.update && traced->publication_sequence == 1
            && traced->support.key == surface.body_key, "completed trace did not return the copied support values");
    require(!finish(after), "the same update was completed twice");
    require(trace.confirm_primary_key(key_read), "the native consumer did not confirm the completed primary key");
    require(!trace.confirm_primary_key(key_read), "the same primary key read was confirmed twice");

    const NativeWaterPrimaryKeyLoad primary_load{
        support_primary_key_load, key_read.stack, key_read.movement_owner, key_read.physics, key_read.record
    };
    auto dispatch_read = key_read;
    dispatch_read.rva = support_primary_key_dispatch;
    start_with_support();
    require(finish(after) && !trace.confirm_primary_key(dispatch_read),
            "a matching dispatch without a primary load proved consumption");
    start_with_support();
    require(finish(after) && trace.capture_primary_key_load(primary_load)
                && trace.confirm_primary_key(dispatch_read) && !trace.confirm_primary_key(dispatch_read),
            "the native consumer did not confirm the current completed support");
    start_with_support();
    auto alternate_load = primary_load;
    alternate_load.rva = support_primary_key_fallback;
    require(finish(after) && trace.capture_primary_key_load(primary_load)
                && !trace.capture_primary_key_load(alternate_load) && !trace.confirm_primary_key(dispatch_read),
            "a fallback with an equal key was accepted as a primary read");
    start_with_support();
    auto crossed_load = primary_load;
    ++crossed_load.record;
    require(finish(after) && !trace.capture_primary_key_load(crossed_load)
                && !trace.confirm_primary_key(dispatch_read), "a different load record confirmed the dispatch");

    const NativeWaterSupportPresenceEntry presence_entry{
        support_presence_entry, key_read.stack - 0x220, token.world + 0x20, key_read.key
    };
    NativeWaterSupportPresenceReturn presence_result{support_presence_return, key_read.stack - 0x1f0, 1};
    const auto offset = std::uint64_t{(expected.handle & 0xffffff) % 42} * 0xc0;
    const NativeWaterSupportPresenceRow presence_row{
        support_presence_row, presence_entry.stack, presence_entry.receiver,
        expected.body - offset, offset, expected.handle
    };
    struct PresenceStack {
        std::array<std::uint64_t, 4> slots;
        std::array<std::uint64_t, 4> returns;
        unsigned reads = 0;
    } presence_stack{
        {presence_entry.stack + 0x28, presence_entry.stack + 0x188,
         presence_entry.stack + 0x1d8, presence_entry.stack + 0x218},
        {token.token.attachment.image_base + 0x3509875, token.token.attachment.image_base + 0x3d0c95d,
         token.token.attachment.image_base + 0x5c2a2a, token.token.attachment.image_base + 0xb0277c}
    };
    const auto read_presence = [](void* context, std::uint64_t address,
                                  std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& stack = *static_cast<PresenceStack*>(context);
        ++stack.reads;
        const auto slot = std::ranges::find(stack.slots, address);
        if (slot == stack.slots.end() || out.size() != sizeof(std::uint64_t)) {
            return 0;
        }
        const auto index = static_cast<std::size_t>(slot - stack.slots.begin());
        std::memcpy(out.data(), &stack.returns[index], out.size());
        return out.size();
    };
    const auto start_presence = [&] {
        start_with_support();
        require(finish(after) && trace.capture_primary_key_load(primary_load)
                    && trace.confirm_primary_key(dispatch_read), "could not confirm the movement lookup");
        presence_stack.reads = 0;
    };
    const auto enter_presence = [&](NativeWaterSupportPresenceEntry entry) {
        return trace.capture_presence_entry(entry, image, read_presence, &presence_stack);
    };
    const auto finish_presence = [&] {
        return trace.capture_presence_return(presence_result, current, read_presence, &presence_stack);
    };
    start_presence();
    auto other_presence = presence_entry;
    other_presence.stack -= 8;
    require(!enter_presence(other_presence) && presence_stack.reads == 0 && enter_presence(presence_entry),
            "an unrelated predicate disturbed the pending lookup");
    require(trace.capture_presence_row(presence_row), "the presence predicate did not confirm the support row");
    const auto present = finish_presence();
    require(present && present->present && present->support && present->support->support.hit.token == token
                && present->receiver == presence_entry.receiver && present->key == key_read.key
                && present->row && present->row->body == expected.body && present->row->handle == expected.handle
                && present->support->actor == player.actor.address && present->support->support.key == key_read.key
                && presence_stack.reads == 5 && !finish_presence(), "positive presence was not tied to the completed support");
    start_presence();
    require(enter_presence(presence_entry) && !finish_presence() && presence_stack.reads == 4,
            "a positive result without the body row confirmed the support");
    const auto reject_presence_row = [&](auto change) {
        start_presence();
        require(enter_presence(presence_entry), "the exact presence entry was refused");
        auto wrong_row = presence_row;
        change(wrong_row);
        require(!trace.capture_presence_row(wrong_row) && !finish_presence() && presence_stack.reads == 4,
                "another body's row confirmed the support");
    };
    reject_presence_row([](auto& row) { row.page += 0x1000; });
    reject_presence_row([](auto& row) { row.handle ^= 0x01000000; });
    reject_presence_row([](auto& row) { row.row_offset += 0xc0; });
    start_presence();
    presence_stack.returns[0] = token.token.attachment.image_base + 0x3509a55;
    presence_result.al = 0;
    require(enter_presence(presence_entry), "the guarded proxy branch was refused");
    const auto absent = finish_presence();
    require(absent && !absent->present && presence_stack.reads == 5, "native absence was not captured");
    presence_result.al = 1;
    start_presence();
    auto wrong_world = presence_entry;
    wrong_world.receiver += 0x100;
    require(!enter_presence(wrong_world) && !finish_presence() && presence_stack.reads == 0,
            "another world reached the presence reader");
    start_presence();
    auto wrong_query = presence_entry;
    ++wrong_query.key;
    require(!enter_presence(wrong_query) && !finish_presence() && presence_stack.reads == 0,
            "a different query key reached the presence reader");
    start_presence();
    const auto exact_consumer = presence_stack.returns[3];
    ++presence_stack.returns[3];
    require(!enter_presence(presence_entry) && !finish_presence() && presence_stack.reads == 4,
            "the wrong consumer return reached the bound presence result");
    presence_stack.returns[3] = exact_consumer;
    start_presence();
    require(enter_presence(presence_entry) && trace.capture_presence_row(presence_row),
            "the original membership world and row were refused");
    ++current->world_generation;
    require(!finish_presence() && presence_stack.reads == 4, "a recycled world inherited presence");
    current = token;
    start_presence();
    require(enter_presence(presence_entry), "the game presence entry was refused");
    trace.report_loss();
    require(!finish_presence() && presence_stack.reads == 4, "a lost route inherited presence");

    constexpr auto contact_stack = call.stack - 0x19a0;
    constexpr auto hit_stack = contact_stack - 0xe30;
    constexpr auto diagnostic_packet = contact_stack + 0x1c0;
    constexpr std::uint64_t result_entries = 0x900000;
    constexpr std::uint64_t selected_offset = 0x58;
    const NativeWaterContactCall diagnostic_contact{support_contact_call, contact_stack, physics_address, diagnostic_packet};
    const NativeWaterSelectedHit diagnostic_hit{
        support_selected_hit, hit_stack, diagnostic_packet, result_entries, selected_offset, subkey
    };
    auto diagnostic_publisher = primary;
    diagnostic_publisher.entry.stack = contact_stack - 8;
    diagnostic_publisher.packet = diagnostic_packet;
    auto diagnostic_key = stores.key;
    diagnostic_key.boundary.stack = diagnostic_publisher.entry.stack - support_publisher_frame_bytes;
    diagnostic_key.packet = diagnostic_packet;
    auto diagnostic_subkey = stores.subkey;
    diagnostic_subkey.boundary.stack = diagnostic_key.boundary.stack;
    diagnostic_subkey.packet = diagnostic_packet;

    struct DiagnosticMemory {
        std::array<CopiedNativeBytes, 28> ranges;
        unsigned hit_reads = 0;
        unsigned record_reads = 0;
        bool release_hit = false;
    };
    std::array<std::array<std::uint8_t, 8>, 16> diagnostic_words{};
    const auto active_stack = call.stack - 0x480;
    const std::array<std::uint64_t, 16> diagnostic_addresses{
        actor_slot, guarded.slots[0], guarded.slots[1], guarded.slots[2], guarded.slots[3],
        presence_stack.slots[0], presence_stack.slots[1], presence_stack.slots[2],
        presence_stack.slots[3], active_stack + 0x28, contact_stack + 0x338,
        call.stack - 0x808, call.stack - 8, hit_stack + 0xd68, hit_stack + 0xda8, contact_stack - 8
    };
    const std::array<std::uint64_t, 16> diagnostic_values{
        player.actor.address, guarded.values[0], guarded.values[1], guarded.values[2], guarded.values[3],
        presence_stack.returns[0], presence_stack.returns[1], presence_stack.returns[2],
        presence_stack.returns[3], image + 0x3cbcd71, image + 0x397b01c, image + 0x3983475,
        image + support_physics_update_return, image + 0x1311831, image + 0x398809d, image + 0x397f0e0
    };
    DiagnosticMemory diagnostic_memory{};
    for (std::size_t i = 0; i < diagnostic_words.size(); ++i) {
        put(diagnostic_words[i], 0, diagnostic_values[i]);
        diagnostic_memory.ranges[i] = {diagnostic_addresses[i], diagnostic_words[i]};
    }
    std::array<std::uint8_t, 12> diagnostic_descriptor{}, diagnostic_hit_keys{};
    put(diagnostic_descriptor, 0, result_entries);
    put(diagnostic_descriptor, 8, std::uint32_t{2});
    put(diagnostic_hit_keys, 0, surface.body_key);
    put(diagnostic_hit_keys, 8, subkey);
    diagnostic_memory.ranges[16] = {hit_stack + 0x170, diagnostic_descriptor};
    diagnostic_memory.ranges[17] = {result_entries + selected_offset + 0x40, diagnostic_hit_keys};
    diagnostic_memory.ranges[18] = guarded.actor;
    diagnostic_memory.ranges[19] = {physics_address, completed_physics};
    diagnostic_memory.ranges[20] = {support_address + 0x1c0, std::span(completed_support).subspan(0x1c0, 0x14)};
    diagnostic_memory.ranges[21] = {support_address, std::span(completed_support).first(0x18)};
    const auto diagnostic_read = [](void* context, std::uint64_t at,
                                    std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& memory = *static_cast<DiagnosticMemory*>(context);
        if (at == support_address + 0x1c0) {
            ++memory.record_reads;
        }
        if (at == result_entries + selected_offset + 0x40) {
            ++memory.hit_reads;
            if (memory.release_hit) {
                return 0;
            }
        }
        for (const auto& range : memory.ranges) {
            if (range.address == at && range.bytes.size() >= out.size()) {
                std::ranges::copy(range.bytes.first(out.size()), out.begin());
                return out.size();
            }
        }
        return 0;
    };
    WaterDiagnostic diagnostic(image, diagnostic_read, &diagnostic_memory);
    auto diagnostic_player = player_copy;
    diagnostic_player.support.controller_packet = diagnostic_packet;
    diagnostic_player.support.publication_packet = diagnostic_packet;
    diagnostic_player.support.contact.address = diagnostic_packet;
    const WaterDiagnosticPublication diagnostic_publication{diagnostic_player, active, world};
    const WaterDiagnosticCompletion diagnostic_completion{
        {physics_address, completed_physics}, {support_address, completed_support}, completed_movement_chain,
        completion.player, active, world
    };
    const WaterDiagnosticCopies diagnostic_copies{token, &diagnostic_publication, &diagnostic_completion};
    const NativeWaterSchedulerBoundary scheduled{
        support_scheduled_call, movement_call.stack + 0x40, scheduler_address, actor_slot, owner_address
    };
    const NativeWaterSchedulerBoundary scheduled_return{
        support_scheduled_return, scheduled.stack, scheduler_address, actor_slot, 0
    };
    const NativeWaterActivePredicateEntry diagnostic_active_entry{
        active_shape_predicate_entry, active_stack, active.receiver, token.token.token
    };
    const NativeWaterActivePredicateResult diagnostic_active_row{
        active_shape_predicate_row, active_stack, active.receiver, presence_row.page, presence_row.row_offset,
        (expected.handle & 0xffffff) / 42, expected.handle
    };
    const NativeWaterActiveShapeReturn diagnostic_active_return{
        active_shape_return_positive, active_stack + 0x30, active.receiver, 1
    };
    const ObservedNativeSelectedActor diagnostic_actor{player.actor.address, player.selected_user.address};
    auto* observer = &diagnostic;
    const auto emit = [&](const WaterUpdateEvent& event) { observer->observe(event, diagnostic_copies); };
    const auto emit_active = [&] {
        emit(diagnostic_active_entry);
        emit(diagnostic_active_row);
        emit(diagnostic_active_return);
    };
    const auto emit_worker = [&] {
        emit(scheduled);
        emit(movement_call);
        emit(movement_guard);
        emit(call);
        emit(diagnostic_contact);
        diagnostic_memory.release_hit = false;
    };
    const auto emit_publication = [&] {
        diagnostic_memory.release_hit = true;
        // The same stack slot now holds the native publisher return.
        emit(diagnostic_publisher);
        emit(diagnostic_key);
        emit(diagnostic_subkey);
    };
    const auto emit_support = [&] {
        emit_worker();
        emit(diagnostic_hit);
        emit_publication();
        emit(after);
        emit(primary_load);
        emit(dispatch_read);
        emit(presence_entry);
        emit(presence_row);
        emit(presence_result);
    };
    emit_support();
    diagnostic.selected(diagnostic_actor);
    emit_active();
    emit(scheduled_return);
    const auto joined = diagnostic.counts();
    require(joined.scheduled == 1 && joined.guarded_actors == 1 && joined.native_store_pairs == 1
                && joined.selected_worker_hits == 1 && joined.selected_hits_published == 1
                && diagnostic_memory.hit_reads == 1
                && joined.publications == 1 && joined.completed_support == 1 && joined.matching_presence == 1
                && joined.primary_key_dispatches == 1 && joined.native_present_rows == 1
                && joined.active_rows == 1 && joined.selected_actors == 1 && joined.same_call_selection == 1
                && joined.same_call_active_row == 1 && joined.same_call_overlap == 1
                && joined.same_call_native_row == 1 && joined.same_call_native_selection == 1
                && joined.same_call_native_overlap == 1 && !joined.lost,
            "the diagnostic did not correlate the complete guarded native observation sequence");
    diagnostic.selected(diagnostic_actor);
    emit_active();
    emit_support();
    emit(scheduled_return);
    require(diagnostic.counts().same_call_overlap == 1 && diagnostic.counts().matching_presence == 2,
            "selection or active observations outside the call leaked into a later overlap");
    emit_support();
    diagnostic.selected(diagnostic_actor);
    emit_active();
    diagnostic.observe(scheduled_return, {});
    require(diagnostic.counts().same_call_overlap == 1, "retirement before scheduler return preserved overlap");
    emit(scheduled);
    emit(movement_call);
    emit(movement_guard);
    emit(call);
    emit(primary);
    emit(stores.key);
    diagnostic.observe(stores.subkey, {});
    diagnostic.observe(after, {});
    emit(scheduled_return);
    require(diagnostic.counts().missing_publication == 1 && diagnostic.counts().missing_completion == 1
                && diagnostic.counts().same_call_overlap == 1,
            "missing copied state was indistinguishable from native rejection");

    const auto matched_hits = diagnostic.counts().selected_hits_published;
    emit_worker();
    auto outside = diagnostic_hit;
    outside.entry_offset = 2 * selected_offset;
    auto wrong_frame = diagnostic_hit;
    wrong_frame.stack -= 8;
    const auto prior_reads = diagnostic_memory.hit_reads;
    emit(wrong_frame);
    emit(outside);
    require(diagnostic_memory.hit_reads == prior_reads, "out-of-bounds or foreign hit read the result array");
    emit(diagnostic_hit);
    emit(outside);
    emit_publication();
    emit(scheduled_return);
    require(diagnostic.counts().selected_hits_published == matched_hits,
            "a rejected later hit inherited the earlier key");
    emit_worker();
    emit(diagnostic_hit);
    emit(diagnostic_contact);
    emit_publication();
    emit(scheduled_return);
    require(diagnostic.counts().selected_hits_published == matched_hits,
            "a new contact query inherited a key from the reused stack");
    emit_worker();
    emit(diagnostic_hit);
    put(diagnostic_hit_keys, 0, surface.body_key + 1);
    emit(diagnostic_hit);
    emit_publication();
    emit(scheduled_return);
    require(diagnostic.counts().selected_hits_published == matched_hits,
            "a result that disagreed with the stored key confirmed the publication");

    put(diagnostic_hit_keys, 0, surface.body_key);
    put(diagnostic_words[5], 0, image + 0x350988b);
    const auto before_raw = diagnostic.counts();
    const auto emit_raw = [&](const WaterUpdateEvent& event) { observer->observe(event, {}); };
    const auto raw_update = [&] {
        emit_worker();
        emit_raw(diagnostic_hit);
        diagnostic_memory.release_hit = true;
        emit_raw(diagnostic_publisher);
        emit_raw(diagnostic_key);
        emit_raw(diagnostic_subkey);
    };
    const auto emit_primary_presence = [&] {
        emit_raw(primary_load);
        emit_raw(dispatch_read);
        emit_raw(presence_entry);
        emit_raw(presence_row);
        emit_raw(presence_result);
    };
    const auto emit_raw_lookup = [&] {
        emit_raw(after);
        emit_primary_presence();
    };
    const auto emit_raw_active = [&](NativeWaterActivePredicateEntry entry, NativeWaterActivePredicateResult row) {
        emit_raw(entry);
        emit_raw(row);
        emit_raw(NativeWaterActiveShapeReturn{active_shape_return_positive, entry.stack + 0x30, entry.receiver, 1});
    };
    auto unrelated_entry = diagnostic_active_entry;
    auto unrelated_row = diagnostic_active_row;
    unrelated_entry.receiver += 0x100;
    unrelated_row.receiver = unrelated_entry.receiver;
    raw_update();
    const auto record_reads = diagnostic_memory.record_reads;
    emit_raw_active(diagnostic_active_entry, diagnostic_active_row);
    emit_raw_lookup();
    emit_raw_active(unrelated_entry, unrelated_row);
    diagnostic.selected(diagnostic_actor);
    emit_raw(scheduled_return);
    const auto raw_result = diagnostic.counts();
    require(raw_result.primary_key_dispatches == before_raw.primary_key_dispatches + 1
                && raw_result.native_present_rows == before_raw.native_present_rows + 1
                && raw_result.completed_support == before_raw.completed_support
                && raw_result.matching_presence == before_raw.matching_presence
                && raw_result.native_active_rows == before_raw.native_active_rows + 2
                && raw_result.same_call_native_row == before_raw.same_call_native_row + 1
                && raw_result.same_call_native_selection == before_raw.same_call_native_selection + 1
                && raw_result.same_call_native_overlap == before_raw.same_call_native_overlap + 1
                && raw_result.same_call_completed_record_overlap == before_raw.same_call_completed_record_overlap
                && raw_result.same_call_overlap == before_raw.same_call_overlap
                && diagnostic_memory.record_reads == record_reads,
            "the native row and selected-actor join required snapshots, depended on the last body, or reread the record");

    const auto reject_raw = [&](auto extra, NativeWaterPhysicsBoundary boundary,
                                NativeWaterPrimaryKeyLoad load, const char* message) {
        raw_update();
        extra();
        emit_raw(boundary);
        emit_raw(load);
        emit_raw(dispatch_read);
        emit_raw(presence_entry);
        emit_raw(presence_row);
        emit_raw(presence_result);
        emit_raw(scheduled_return);
        require(diagnostic.counts().primary_key_dispatches == raw_result.primary_key_dispatches
                    && diagnostic.counts().native_present_rows == raw_result.native_present_rows, message);
    };
    reject_raw([] {}, after, alternate_load, "the alternate key confirmed the observed primary contact");
    reject_raw([] {}, after, crossed_load, "a replaced record confirmed the observed primary contact");
    auto wrong_physics_return = after;
    ++wrong_physics_return.physics;
    reject_raw([] {}, wrong_physics_return, primary_load, "a crossed physics return kept the observed contact");
    auto later_publisher = diagnostic_publisher;
    later_publisher.caller_return_rva = 0x3977d55;
    reject_raw([&] { emit_raw(later_publisher); }, after, primary_load,
               "a later native publisher reused an earlier observed contact");

    raw_update();
    emit_raw(after);
    emit_raw(primary_load);
    emit_raw(dispatch_read);
    emit_raw(presence_entry);
    auto inconsistent_row = presence_row;
    inconsistent_row.receiver += 0x100;
    emit_raw(inconsistent_row);
    emit_raw(presence_result);
    emit_raw(scheduled_return);
    require(diagnostic.counts().native_present_rows == raw_result.native_present_rows,
            "the wrong receiver confirmed the observed presence row");

    const auto reject_overlap = [&](auto active, auto selection, const char* message) {
        const auto before = diagnostic.counts();
        raw_update();
        emit_raw_lookup();
        active();
        selection();
        emit_raw(scheduled_return);
        require(diagnostic.counts().same_call_native_overlap == before.same_call_native_overlap, message);
    };
    const auto selected_here = [&] { diagnostic.selected(diagnostic_actor); };
    reject_overlap([&] { emit_raw_active(unrelated_entry, unrelated_row); }, selected_here,
                   "a different world receiver joined the observed native row");
    reject_overlap([&] {
        auto changed_row = diagnostic_active_row;
        changed_row.page += 0xc0;
        emit_raw_active(diagnostic_active_entry, changed_row);
    }, selected_here, "a different row address joined the observed native row");
    reject_overlap([&] {
        emit_raw_active(diagnostic_active_entry, diagnostic_active_row);
        emit_raw(diagnostic_active_entry);
        emit_raw(NativeWaterActiveShapeReturn{active_shape_return_negative, active_stack + 0x30, active.receiver, 0});
    }, selected_here, "a later negative shape check retained the earlier active row");
    reject_overlap([&] { emit_raw_active(diagnostic_active_entry, diagnostic_active_row); }, [&] {
        diagnostic.selected(diagnostic_actor);
        diagnostic.selected({diagnostic_actor.actor, diagnostic_actor.selected_user + 8});
    }, "an intervening selection change still confirmed the guarded actor");
    diagnostic.selected(diagnostic_actor);
    reject_overlap([&] { emit_raw_active(diagnostic_active_entry, diagnostic_active_row); }, [] {},
                   "selection outside the scheduler call joined the guarded actor");
    reject_overlap([] {}, selected_here, "the next scheduler call inherited the active row");

    const auto before_overflow = diagnostic.counts();
    raw_update();
    emit_raw_lookup();
    emit_raw_active(diagnostic_active_entry, diagnostic_active_row);
    for (std::uint32_t i = 0; i < 8; ++i) {
        auto extra_entry = diagnostic_active_entry;
        auto extra_row = diagnostic_active_row;
        extra_row.handle = i + 42;
        extra_row.page_index = 1;
        extra_row.row_offset = std::uint64_t{i} * 0xc0;
        extra_entry.token_argument = (std::uint64_t{1} << 63) | extra_row.handle;
        emit_raw_active(extra_entry, extra_row);
    }
    diagnostic.selected(diagnostic_actor);
    emit_raw(scheduled_return);
    require(diagnostic.counts().active_row_overflow == before_overflow.active_row_overflow + 1
                && diagnostic.counts().same_call_native_overlap == before_overflow.same_call_native_overlap + 1,
            "a full active row buffer hid its overflow or lost its recorded match");

    WaterDiagnosticCopies owned_record{};
    owned_record.copy_completed_record = true;
    const auto native_record_baseline = diagnostic.counts().native_completed_records;
    raw_update();
    const auto exact_record_reads = diagnostic_memory.record_reads;
    diagnostic.observe(after, owned_record);
    emit_primary_presence();
    emit_raw_active(diagnostic_active_entry, diagnostic_active_row);
    diagnostic.selected(diagnostic_actor);
    emit_raw(scheduled_return);
    const auto verified_record_overlap = diagnostic.counts().same_call_completed_record_overlap;
    require(diagnostic.counts().native_completed_records == native_record_baseline + 1
                && verified_record_overlap == before_raw.same_call_completed_record_overlap + 1
                && diagnostic.counts().completed_support == before_raw.completed_support
                && diagnostic_memory.record_reads == exact_record_reads + 1,
            "the owned final record did not follow its native key through selected actor and active row correlation");

    reject_overlap([&] { emit_raw_active(unrelated_entry, unrelated_row); }, selected_here,
                   "an unrelated row reused the previous protected record");
    require(diagnostic.counts().same_call_completed_record_overlap == verified_record_overlap,
            "the next scheduler call inherited protected record verification");

    const auto completion_primary_baseline = diagnostic.counts().primary_key_dispatches;
    const auto reject_completed_record = [&](auto change, unsigned reads, const char* message) {
        raw_update();
        const auto before = diagnostic_memory.record_reads;
        change();
        diagnostic.observe(after, owned_record);
        emit_primary_presence();
        emit_raw_active(diagnostic_active_entry, diagnostic_active_row);
        diagnostic.selected(diagnostic_actor);
        emit_raw(scheduled_return);
        require(diagnostic.counts().native_completed_records == native_record_baseline + 1
                    && diagnostic.counts().same_call_completed_record_overlap == verified_record_overlap
                    && diagnostic.counts().primary_key_dispatches == completion_primary_baseline
                    && diagnostic_memory.record_reads == before + reads, message);
    };
    reject_completed_record([&] { put(completed_physics, 0x10, std::uint32_t{0}); }, 0,
                            "an unreferenced physics object led to a support payload read");
    put(completed_physics, 0x10, std::uint32_t{1});
    reject_completed_record([&] { put(completed_physics, 0x2c0, support_address + 0x400); }, 0,
                            "a replaced record was read after the owned physics return");
    put(completed_physics, 0x2c0, support_address);
    reject_completed_record([&] { put(completed_support, 0, image + 0x56abc00); }, 0,
                            "an unexpected support type led to a payload read");
    put(completed_support, 0, image + 0x60cd660);
    reject_completed_record([&] { put(completed_support, 8, std::uint64_t{0}); }, 0,
                            "a support object with disabled references led to a payload read");
    put(completed_support, 8, std::uint64_t{0xffffffff});
    reject_completed_record([&] { put(completed_support, 0x10, std::uint64_t{0}); }, 0,
                            "a released support record led to a payload read");
    put(completed_support, 0x10, std::uint64_t{1});
    reject_completed_record([&] { diagnostic_memory.ranges[21].bytes = std::span(completed_support).first(0x17); },
                            0, "a partial support header led to a payload read");
    diagnostic_memory.ranges[21].bytes = std::span(completed_support).first(0x18);
    reject_completed_record([&] { put(completed_support, 0x1d0, subkey + 1); }, 1,
                            "a different subkey reused the earlier native publication");
    put(completed_support, 0x1d0, subkey);
    reject_completed_record([&] { emit_raw(later_publisher); }, 0,
                            "a later reset reused an earlier record even though its bytes still matched");

    constexpr std::uint64_t body_tls = 0x910000;
    const auto body_stack = dispatch_read.stack - 0x220;
    NativeWaterGuardedBodyReturn body_return{
        guarded_water_body_return, body_stack, body_tls, token.token.token, active.body.address
    };
    std::array<std::uint8_t, 1> body_guard{0x47};
    std::array<std::uint8_t, 4> body_tls_mode{};
    std::array<std::uint8_t, 0x8d> guarded_body_bytes{};
    std::ranges::copy(active.body.bytes.first(guarded_body_bytes.size()), guarded_body_bytes.begin());
    require(body_stack + 0x188 == diagnostic_addresses[6]
                && body_stack + 0x1d8 == diagnostic_addresses[7]
                && body_stack + 0x218 == diagnostic_addresses[8],
            "the guarded lookup did not reuse the native presence return slots");
    diagnostic_memory.ranges[22] = {body_stack + 0x1b0, body_guard};
    diagnostic_memory.ranges[23] = {body_tls + 0xfa4b0, body_tls_mode};
    diagnostic_memory.ranges[24] = world.context_slot;
    diagnostic_memory.ranges[25] = {world.context.address + 0x60, world.context.bytes.subspan(0x60, 8)};
    diagnostic_memory.ranges[26] = active.page_pointer;
    diagnostic_memory.ranges[27] = {active.body.address, guarded_body_bytes};
    auto body_copies = diagnostic_copies;
    body_copies.guarded_body_world = &world;
    const auto emit_body = [&](NativeWaterGuardedBodyReturn body_event, const WaterDiagnosticCopies& copies) {
        // The second native call reuses the first call's return slot.
        put(diagnostic_words[6], 0, image + 0x3d0c987);
        observer->observe(body_event, copies);
        put(diagnostic_words[6], 0, diagnostic_values[6]);
    };
    const auto guarded_baseline = diagnostic.counts();
    emit_support();
    diagnostic.selected(diagnostic_actor);
    auto wrong_stack = body_return;
    ++wrong_stack.stack;
    emit_body(wrong_stack, body_copies);
    emit(body_return);
    auto stale_body_copies = body_copies;
    ++stale_body_copies.current->world_generation;
    emit_body(body_return, stale_body_copies);
    require(diagnostic.counts().guarded_body_checks == guarded_baseline.guarded_body_checks,
            "an unrelated callback, missing lifetime or retired world reached the guarded body reader");
    emit_body(body_return, body_copies);
    emit(scheduled_return);
    require(diagnostic.counts().guarded_body_checks == guarded_baseline.guarded_body_checks + 1
                && diagnostic.counts().same_call_overlap == guarded_baseline.same_call_overlap + 1,
            "the guarded movement body did not join current selection and completed support");
    emit_support();
    diagnostic.selected(diagnostic_actor);
    emit_body(body_return, body_copies);
    guarded_body_bytes[0x8c] = 0;
    emit_body(body_return, body_copies);
    emit(scheduled_return);
    require(diagnostic.counts().guarded_body_checks == guarded_baseline.guarded_body_checks + 3
                && diagnostic.counts().same_call_overlap == guarded_baseline.same_call_overlap + 1,
            "a newer inactive guarded body did not clear the earlier active observation");

    guarded_body_bytes[0x8c] = 1;
    const auto native_body_baseline = diagnostic.counts().same_call_bound_record_overlap;
    const auto native_body_update = [&](const WaterDiagnosticCopies& completion) {
        raw_update();
        diagnostic.observe(after, completion);
        emit_primary_presence();
    };
    const auto emit_native_body_return = [&](const WaterDiagnosticCopies& copies) {
        diagnostic.observe(scheduled_return, copies);
    };
    native_body_update(owned_record);
    emit_body(body_return, body_copies);
    diagnostic.selected(diagnostic_actor);
    emit_native_body_return(body_copies);
    const auto matched_native_body = diagnostic.counts().same_call_bound_record_overlap;
    require(matched_native_body == native_body_baseline + 1,
            "the native completed record did not join its guarded body and fresh player selection");

    native_body_update({});
    emit_body(body_return, body_copies);
    diagnostic.selected(diagnostic_actor);
    emit_native_body_return(body_copies);
    native_body_update(owned_record);
    emit_body(body_return, body_copies);
    emit_native_body_return(body_copies);
    native_body_update(owned_record);
    emit_body(body_return, body_copies);
    diagnostic.selected(diagnostic_actor);
    emit_native_body_return(stale_body_copies);
    native_body_update(owned_record);
    emit_raw_active(diagnostic_active_entry, diagnostic_active_row);
    diagnostic.selected(diagnostic_actor);
    emit_native_body_return(body_copies);
    native_body_update(owned_record);
    emit_body(body_return, body_copies);
    emit_body(body_return, {});
    diagnostic.selected(diagnostic_actor);
    emit_native_body_return(body_copies);
    require(diagnostic.counts().same_call_bound_record_overlap == matched_native_body,
            "an unverified record, missing selection, replaced lifetime or unguarded row counted as a protected match");

    struct BodyProvider {
        std::optional<BoundNativeWaterToken> token;
        NativePhysicsWorldCopy world;
        unsigned copies = 0;
    } body_provider{token, world};
    WaterDiagnostic body_diagnostic(image, diagnostic_read, &diagnostic_memory, {
        &body_provider,
        [](void* context, std::uint64_t key) noexcept {
            const auto& provider = *static_cast<BodyProvider*>(context);
            return provider.token && provider.token->token.token == key ? provider.token : std::nullopt;
        },
        [](void* context, const BoundNativeWaterToken&, NativeWaterGuardedBodyReturn,
           NativeWaterGuardedBodyWorldStorage&) noexcept {
            auto& provider = *static_cast<BodyProvider*>(context);
            ++provider.copies;
            return std::optional{provider.world};
        },
    });
    observer = &body_diagnostic;
    const auto reads_before_bound = diagnostic_memory.record_reads;
    raw_update();
    emit_body(body_return, {});
    require(body_provider.copies == 0, "the body provider read before the preceding native presence result");
    emit_raw_lookup();
    emit_body(body_return, {});
    body_diagnostic.selected(diagnostic_actor);
    emit_raw(scheduled_return);
    auto bound = body_diagnostic.counts();
    require(bound.same_call_bound_body_overlap == 1 && bound.same_call_bound_record_overlap == 0
                && bound.native_completed_records == 0 && diagnostic_memory.record_reads == reads_before_bound,
            "the consumed native key, guarded body and fresh selection did not join without a raw completion read");
    const auto body = body_diagnostic.take_bound_water_body();
    require(body && body->selected.actor == diagnostic_actor.actor
                && body->selected.selected_user == diagnostic_actor.selected_user && body->token == token
                && body->row.body == body_return.body && body->row.handle == presence_row.handle
                && body->publication.stamp.update == 1 && body->publication.stamp.sequence == 1
                && body->publication.record == support_address && body->publication.key == surface.body_key
                && body->publication.subkey == subkey && !body_diagnostic.take_bound_water_body(),
            "the one-shot guarded body lost the selected actor, publication values or exact current lifetime");

    raw_update();
    emit_raw_lookup();
    emit_body(body_return, {});
    body_diagnostic.selected(diagnostic_actor);
    body_provider.token.reset();
    emit_raw(scheduled_return);
    raw_update();
    emit_raw_lookup();
    emit_body(body_return, {});
    body_diagnostic.selected(diagnostic_actor);
    emit_raw(scheduled_return);
    require(body_diagnostic.counts().same_call_bound_body_overlap == 1 && body_provider.copies == 2
                && !body_diagnostic.take_bound_water_body(),
            "a retired candidate survived scheduler return or caused another protected copy");

    body_provider.token = token;
    const auto joined_body = [&] {
        raw_update();
        emit_raw_lookup();
        emit_body(body_return, {});
        body_diagnostic.selected(diagnostic_actor);
    };
    joined_body();
    emit_raw(diagnostic_publisher);
    emit_raw(scheduled_return);
    require(!body_diagnostic.take_bound_water_body(),
            "a later native publication left an earlier guarded body eligible");

    joined_body();
    emit_raw(diagnostic_active_entry);
    emit_raw(NativeWaterActiveShapeReturn{
        active_shape_return_negative, diagnostic_active_entry.stack + 0x30, diagnostic_active_entry.receiver, 0});
    emit_raw(scheduled_return);
    require(!body_diagnostic.take_bound_water_body(),
            "a later inactive shape left a guarded body eligible");

    joined_body();
    emit_raw(scheduled_return);
    body_diagnostic.selected(diagnostic_actor);
    require(!body_diagnostic.take_bound_water_body(),
            "the one-shot result outlived a subsequent selection observation");
    observer = &diagnostic;

    const auto reject_key = [&](auto alter, const char* failure) {
        start_with_support();
        require(finish(after).has_value(), "the update did not produce a primary-key expectation");
        auto changed = key_read;
        alter(changed);
        require(!trace.confirm_primary_key(changed) && !trace.confirm_primary_key(key_read), failure);
    };
    reject_key([](auto& read) { read.rva = 0xb0276f; }, "the alternate-key route confirmed the primary key");
    reject_key([](auto& read) { ++read.caller_return_rva; }, "another caller confirmed the primary key");
    reject_key([](auto& read) { read.stack -= 0x10; }, "another consumer frame confirmed the primary key");
    reject_key([](auto& read) { ++read.movement_owner; }, "another movement owner confirmed the primary key");
    reject_key([](auto& read) { ++read.physics; }, "another physics receiver confirmed the primary key");
    reject_key([](auto& read) { ++read.record; }, "another support record confirmed the primary key");
    reject_key([](auto& read) { read.key = UINT64_MAX; }, "a cleared key confirmed the primary key");

    start_with_support();
    require(finish(after).has_value(), "the update before the next movement call did not complete");
    require(trace.movement_call(movement_call) && !trace.confirm_primary_key(key_read),
            "a new movement invocation without physics reused an earlier support key");

    start_with_support();
    require(finish(after).has_value(), "the update before the unpaired publisher did not complete");
    require(!trace.publisher(primary) && !trace.confirm_primary_key(key_read),
            "an intervening publisher left an old primary-key expectation active");

    start_with_support();
    require(finish(after).has_value(), "the update before reported loss did not complete");
    trace.report_loss();
    require(!trace.confirm_primary_key(key_read), "a lost observation left an old primary-key expectation active");

    start_with_support();
    completed_actor[0x94] = 0;
    require(!finish(after), "trace completion ignored a lost player selection");
    completed_actor[0x94] = actor[0x94];

    const auto stale_stamp = start_with_support();
    auto reset = primary;
    reset.caller_return_rva = 0x3977d55;
    require(!trace.publisher(reset), "a reset was admitted as a selected support sample");
    require(!trace.observe(stale_stamp, token, active, player_copy, stores, world) && !finish(after),
            "the late reset failed to discard the earlier support");

    start_with_support();
    trace.publisher(reset);
    const auto new_stamp = trace.publisher(primary);
    require(new_stamp && new_stamp->sequence == 3 && trace.observe(*new_stamp, token, active, player_copy, stores, world)
            && finish(after), "a later qualified publication did not supersede a reset");

    start_with_support();
    trace.report_loss();
    require(!finish(after), "a trace with a lost event was published");

    start_with_support();
    auto unknown = primary;
    ++unknown.caller_return_rva;
    require(!trace.publisher(unknown) && !finish(after), "an unknown nested publisher was ignored");

    start_with_support();
    auto wrong_return = after;
    wrong_return.stack -= 0x100;
    require(!finish(wrong_return) && !finish(after), "a nested return did not invalidate the trace");

    start_with_support();
    require(!trace.begin(call) && !finish(after), "a re-entrant outer update was accepted");

    start_with_support();
    current.reset();
    require(!finish(after), "retired support survived through trace completion");
    current = token;

    require(trace.begin(call), "trace did not recover after the completed retired update");
    const auto packet_stamp = trace.publisher(primary);
    auto wrong_packet = player_copy;
    ++wrong_packet.support.publication_packet;
    require(packet_stamp && !trace.observe(*packet_stamp, token, active, wrong_packet, stores, world) && !finish(after),
            "support from a different packet was accepted");

    put(movement, 0x68, player.actor.address + 1);
    require(!match_player(player_copy), "movement owned by a different actor was accepted");
    put(movement, 0x68, player.actor.address);
    put(support, 0x1c0, UINT64_MAX);
    require(!match_player(player_copy), "the selected actor did not publish this support");
    put(support, 0x1c0, surface.body_key);

    const auto reject = [&](auto alter, const char* failure) {
        const auto before = copy;
        alter(copy);
        require(!match(), failure);
        copy = before;
    };
    reject([&](auto& c) { c.hit = surface; }, "the fallback hit was accepted as native support");
    reject([](auto& c) { ++c.publication_receiver; }, "support from another physics receiver admitted");
    reject([](auto& c) { ++c.publication_packet; }, "publication from another contact packet admitted");
    reject([](auto& c) { ++c.subkey_store_rva; }, "a partial support publication admitted");
    reject([](auto& c) { ++c.hit.classified_key; }, "a different classified support key admitted");
    reject([](auto& c) { ++c.hit.returned_top_shape; }, "a different top shape admitted");
    put(result_array, 8, std::uint32_t{1});
    require(!match(), "a hit outside the result array was accepted");
    put(result_array, 8, std::uint32_t{2});
    put(support, 0x1c0, UINT64_MAX);
    require(!match(), "a cleared key was accepted with the old subkey");
    put(support, 0x1c0, surface.body_key);
    contact[0x84] = 2;
    require(!match(), "a discarded contact packet was accepted");
    contact[0x84] = 0;
    put(support, 0x1d0, subkey + 1);
    require(!match(), "a mismatched published subkey was accepted");
    put(support, 0x1d0, subkey);
    put(raw, 0x70, subkey + 1);
    require(!match(), "a different raw support subkey was accepted");
}

void verify_native_actor_physics_mode_write()
{
    constexpr std::uint64_t image_base = 0x140000000;
    constexpr std::uint64_t actor_address = 0x610000;
    constexpr std::uint64_t component_address = 0x620000;
    constexpr std::uint64_t root_address = 0x630000;
    constexpr std::uint64_t movement_address = 0x640000;
    constexpr std::uint64_t context_address = 0x650000;
    constexpr std::uint64_t physics_address = 0x660000;
    std::array<std::uint8_t, 0x70> actor{};
    std::array<std::uint8_t, 0x48> component{};
    std::array<std::uint8_t, 0xd0> root{};
    std::array<std::uint8_t, 0x3ae> movement{};
    std::array<std::uint8_t, 0x148> context{};
    std::array<std::uint8_t, 0x2ef> before{};
    put(actor, 0, image_base + 0x5914848);
    put(actor, 0x68, component_address);
    put(component, 0x40, root_address);
    put(root, 0xc8, movement_address);
    put(movement, 0x60, context_address);
    put(context, 0x140, physics_address);
    put(before, 0, image_base + 0x608bd18);
    auto after = before;
    movement[0x3ad] = 1;
    after[0x2ee] = 2;
    NativeActorPhysicsModeWriteCopy copy{
        image_base, 0x96063d, 0x9755ec, 0x975603, 0x397cdbf, movement_address, physics_address, 2, 2,
        {actor_address, actor}, {component_address, component}, {root_address, root},
        {movement_address, movement}, {context_address, context},
        {physics_address, before}, {physics_address, after}
    };
    require(match_native_actor_physics_mode_write(copy) == 2, "actor mode override was refused");
    copy.update_return_rva = 0x960e75;
    require(match_native_actor_physics_mode_write(copy) == 2, "second movement update caller was refused");

    auto wrong = copy;
    wrong.setter_return_rva = 0x3977d03;
    require(!match_native_actor_physics_mode_write(wrong), "physics reset was admitted as an actor selection");
    wrong = copy;
    wrong.setter_return_rva = 0x3983267;
    require(!match_native_actor_physics_mode_write(wrong), "reset recovery was admitted as an actor selection");
    wrong = copy;
    wrong.store_rva = 0x397cdc6;
    require(!match_native_actor_physics_mode_write(wrong), "an unobserved mode store was admitted");
    wrong = copy;
    wrong.physics_after.address += 1;
    require(!match_native_actor_physics_mode_write(wrong), "unrelated physics snapshot was admitted");
    wrong = copy;
    wrong.setter_mode = 1;
    require(!match_native_actor_physics_mode_write(wrong), "selector and setter disagreement was admitted");
    wrong = copy;
    wrong.physics_after.bytes = wrong.physics_after.bytes.first(0x2ee);
    require(!match_native_actor_physics_mode_write(wrong), "truncated mode snapshot was admitted");
    put(root, 0xc8, movement_address + 1);
    require(!match_native_actor_physics_mode_write(copy), "another actor's movement was admitted");
    put(root, 0xc8, movement_address);
    before[0x2ee] = 2;
    require(!match_native_actor_physics_mode_write(copy), "unchanged mode was admitted as a store");

    movement[0x3ad] = 0;
    before[0x2ee] = 1;
    require(!match_native_actor_physics_mode_write(copy), "mode 2 without its override was admitted");
    copy.selector_mode = 0;
    copy.setter_mode = 0;
    after[0x2ee] = 0;
    require(match_native_actor_physics_mode_write(copy) == 0, "valid mode 0 was lost");
    before[0x2ee] = 3;
    copy.selector_mode = 1;
    copy.setter_mode = 1;
    after[0x2ee] = 1;
    require(match_native_actor_physics_mode_write(copy) == 1, "valid selection from reset mode was refused");
}

void verify_native_actor_swimability_cache()
{
    constexpr std::uint64_t image = 0x140000000;
    constexpr std::uint64_t condition_address = 0x600000;
    constexpr std::uint64_t actor_address = 0x610000;
    constexpr std::uint64_t component_address = 0x620000;
    constexpr std::uint64_t root_address = 0x630000;
    constexpr std::uint64_t status_address = 0x640000;
    std::array<std::uint8_t, 8> condition{};
    std::array<std::uint8_t, 0x70> actor{};
    std::array<std::uint8_t, 0x48> component{};
    std::array<std::uint8_t, 0xe0> root{};
    std::array<std::uint8_t, 0x162> status{};
    put(condition, 0, image + 0x5c7c5d8);
    put(actor, 0, image + 0x5915278);
    put(actor, 0x68, component_address);
    put(component, 0x40, root_address);
    put(root, 0xd8, status_address);
    status[0x160] = 1;
    NativeActorSwimabilityCacheCopy copy{
        image, 0x5bb1b0, 0x24ca80d, actor_address, status_address, 0, 2, 2,
        {condition_address, condition}, {actor_address, actor}, {component_address, component},
        {root_address, root}, {status_address, status}
    };
    require(match_native_actor_swimability_cache(copy) == 2, "unavailable native condition was not preserved");
    status[0x161] = 1;
    copy.actor_result = 1;
    copy.condition_result = 1;
    require(match_native_actor_swimability_cache(copy) == 1, "affirmative native condition was refused");
    status[0x15a] = 1;
    copy.actor_result = 0;
    copy.condition_result = 0;
    require(match_native_actor_swimability_cache(copy) == 0, "negative native condition was lost");

    auto wrong = copy;
    wrong.actor_result = 1;
    require(!match_native_actor_swimability_cache(wrong), "conflicting virtual result was admitted");
    wrong = copy;
    wrong.condition_result = 2;
    require(!match_native_actor_swimability_cache(wrong), "conflicting condition result was admitted");
    wrong = copy;
    wrong.query_gate_al = 1;
    require(!match_native_actor_swimability_cache(wrong), "spatial query was admitted as a cached read");
    wrong = copy;
    wrong.actor_virtual_receiver += 1;
    require(!match_native_actor_swimability_cache(wrong), "another actor was admitted");
    wrong = copy;
    wrong.query_gate_receiver += 1;
    require(!match_native_actor_swimability_cache(wrong), "another status owner was admitted");
    wrong = copy;
    wrong.status_owner.bytes = wrong.status_owner.bytes.first(0x161);
    require(!match_native_actor_swimability_cache(wrong), "short status copy was admitted");
    put(condition, 0, image + 0x5c7c5a0);
    require(!match_native_actor_swimability_cache(copy), "head-in-water condition was admitted");
    put(condition, 0, image + 0x5c7c5d8);
    status[0x160] = 0;
    require(!match_native_actor_swimability_cache(copy), "stale status was admitted without recomputing");
}

void verify_native_player_water_state_write()
{
    constexpr std::uint64_t image = 0x140000000;
    constexpr std::uint64_t actor_address = 0x610000;
    constexpr std::uint64_t component_address = 0x620000;
    constexpr std::uint64_t root_address = 0x630000;
    constexpr std::uint64_t status_address = 0x640000;
    constexpr std::uint64_t user_address = 0x650000;
    std::array<std::uint8_t, 0xa8> actor{};
    std::array<std::uint8_t, 0xd8> user{};
    std::array<std::uint8_t, 0x48> component{};
    std::array<std::uint8_t, 0xe0> root{};
    std::array<std::uint8_t, 0x1be1> before{};
    std::array<std::uint8_t, 0x1be1> after{};
    put(actor, 0, image + 0x5914848);
    put(actor, 0x68, component_address);
    actor[0x94] = 1;
    put(actor, 0xa0, user_address);
    put(user, 0xd0, actor_address);
    put(component, 0x40, root_address);
    put(root, 0xd8, status_address);

    NativePlayerWaterStateWriteCopy copy{
        1, image, 0x7e6ace, 0x7e6aec, 0x7e646d, 0x7e64a3, actor_address,
        actor_address, status_address, 1, 1, {actor_address, actor},
        {component_address, component}, {root_address, root}, {user_address, user},
        {status_address, before}, {status_address, after}
    };
    before[0x15a] = 1;
    after[0x1be0] = 1;
    const auto enabled = match_native_player_water_state_write(copy);
    require(enabled && !enabled->previous && enabled->current, "rising selected-player state was not matched");

    before[0x15a] = 0;
    before[0x158] = 1;
    before[0x1be0] = 1;
    after[0x1be0] = 0;
    copy.water_test_al = 0;
    const auto cleared = match_native_player_water_state_write(copy);
    require(cleared && cleared->previous && !cleared->current, "clearing did not use the distinct +0x52 flag");
    before[0x1be0] = 0;
    const auto unchanged = match_native_player_water_state_write(copy);
    require(unchanged && !unchanged->previous && !unchanged->current, "unchanged state was not matched");

    auto wrong = copy;
    wrong.selected_actor_al = 0;
    require(!match_native_player_water_state_write(wrong), "nonselected actor was admitted");
    wrong = copy;
    wrong.status_read_rva = 0x7e6b95;
    require(!match_native_player_water_state_write(wrong), "alternate virtual path was admitted");
    wrong = copy;
    wrong.water_test_actor += 1;
    require(!match_native_player_water_state_write(wrong), "different actor at the water test was admitted");
    wrong = copy;
    wrong.status_after.address += 1;
    require(!match_native_player_water_state_write(wrong), "different write target was admitted");
    wrong = copy;
    wrong.state_store_rva += 1;
    require(!match_native_player_water_state_write(wrong), "unobserved state store was admitted");
    after[0x1be0] = 1;
    require(!match_native_player_water_state_write(copy), "result inconsistent with the write was admitted");
    after[0x1be0] = 0;
    put(user, 0xd0, actor_address + 1);
    require(!match_native_player_water_state_write(copy), "same-user actor without main actor identity was admitted");
    put(user, 0xd0, actor_address);
    actor[0x94] = 0;
    require(!match_native_player_water_state_write(copy), "inactive selected actor was admitted");

    actor[0x94] = 1;
    put(after, 8, actor_address);
    std::array<std::uint8_t, 0x70> working{};
    working[0x52] = 1;
    auto published = working;
    NativePlayerWaterStatusPublicationCopy publication{
        1, 0x7e0ebe, 0x7e10ef, 0x7e05d2, 0x7e05f1, 0x7e069c, status_address,
        {status_address, after}, {status_address + 0x1478, working}, {status_address + 0x108, published}
    };
    const auto observed = match_native_player_water_status_publication(copy, publication);
    require(observed && !observed->earlier_write.current && observed->published_flag,
            "earlier player state was conflated with the later cache publication");

    ++publication.update_invocation;
    require(!match_native_player_water_status_publication(copy, publication), "unrelated update was admitted");
    --publication.update_invocation;
    publication.after_copy_rva = 0x7e065c;
    require(!match_native_player_water_status_publication(copy, publication), "incomplete copy was admitted");
    publication.after_copy_rva = 0x7e069c;
    publication.published_record.address += 1;
    require(!match_native_player_water_status_publication(copy, publication), "unrelated destination was admitted");
    publication.published_record.address -= 1;
    published.back() = 1;
    require(!match_native_player_water_status_publication(copy, publication), "partial publication was admitted");
    published.back() = 0;
    after[0x15a] = 1;
    require(!match_native_player_water_status_publication(copy, publication), "intervening cache change was admitted");
}

void verify_native_navigation_tile()
{
    constexpr std::uint64_t image_base = 0x140000000;
    constexpr std::uint64_t level_address = 0x410000;
    constexpr std::uint64_t table_address = 0x420000;
    constexpr std::uint64_t tile_address = 0x430000;
    constexpr std::array<std::int32_t, 3> coordinates{-1, 4, 8};
    std::array<std::uint8_t, 0x1a4> level{};
    std::array<std::uint8_t, 8> slot{};
    std::array<std::uint8_t, 0xa8> tile{};
    put(level, 0, image_base + 0x5cbdf98);
    put(level, 0x170, std::array<std::int32_t, 3>{-1, 3, 7});
    put(level, 0x17c, std::array<std::int32_t, 3>{0, 4, 9});
    put(level, 0x18c, std::int32_t{2});
    put(level, 0x190, std::int32_t{3});
    put(level, 0x198, table_address);
    put(level, 0x1a0, std::uint32_t{12});
    put(slot, 0, tile_address);
    put(tile, 0x90, coordinates);
    put(tile, 0xa0, level_address);
    const NativeNavigationTileReadCopy copy{
        image_base, 23, 0x217c9dc, 0x217ca32, 4, level_address, tile_address, tile_address, coordinates,
        {level_address, level}, {table_address + 32, slot}, {tile_address, tile}
    };
    const auto observed = match_native_navigation_tile_read(copy);
    require(observed && observed->level == level_address && observed->level_generation == 23
            && observed->tile == tile_address && observed->coordinates == coordinates,
            "exact navigation tile dispatch refused");
    auto wrong = copy;
    wrong.sample_call_rva++;
    require(!match_native_navigation_tile_read(wrong), "unrelated navigation sample site admitted");
    wrong = copy;
    wrong.lookup_index = 12;
    wrong.tile_slot.address = table_address + 96;
    require(!match_native_navigation_tile_read(wrong), "navigation slot beyond live table admitted");
    wrong = copy;
    wrong.tile_slot.address += 8;
    require(!match_native_navigation_tile_read(wrong), "unrelated navigation slot admitted");
    wrong = copy;
    wrong.sample_receiver += 8;
    require(!match_native_navigation_tile_read(wrong), "unrelated navigation sample receiver admitted");
    wrong = copy;
    wrong.coordinates[0] = -2;
    put(tile, 0x90, wrong.coordinates);
    require(!match_native_navigation_tile_read(wrong), "out-of-bounds navigation tile admitted");
    require(!match_native_navigation_tile_read(copy), "reused navigation slot coordinates admitted");
    put(tile, 0x90, coordinates);
    put(tile, 0xa0, level_address + 8);
    require(!match_native_navigation_tile_read(copy), "navigation tile owned by a different level admitted");
    put(tile, 0xa0, level_address);
    level[0x15] = 1;
    require(!match_native_navigation_tile_read(copy), "retired navigation level admitted");
}

void verify_native_navigation_cache_refresh()
{
    constexpr std::uint64_t level_address = 0x410000;
    constexpr std::uint64_t tile_address = 0x430000;
    constexpr std::uint64_t geometry_address = 0x440000;
    constexpr std::uint64_t block_table = 0x450000;
    constexpr std::uint64_t block_address = block_table + 15 * 0x30;
    constexpr std::uint64_t cell_table = 0x460000;
    constexpr std::uint64_t cell_address = cell_table + 23 * 11;
    constexpr std::uint64_t coordinates_address = 0x470000;
    constexpr std::uint64_t sample_address = 0x480000;
    constexpr std::uint64_t provider_address = 0x490000;
    constexpr std::uint64_t image = 0x140000000;
    const ObservedNavigationTileRead selected{image, level_address, 23, tile_address, {-1, 4, 8}};
    std::array<std::uint8_t, 8> provider_type{};
    std::array<std::uint8_t, 8> provider_slot{};
    std::array<std::uint8_t, 8> owner_slot{};
    put(provider_type, 0, image + 0x60e16a0);
    put(provider_slot, 0, provider_address);
    put(owner_slot, 0, provider_address);
    std::array<std::uint8_t, 0x150> level{};
    std::array<std::uint8_t, 0xb0> tile{};
    std::array<std::uint8_t, 0x38> geometry{};
    std::array<std::uint8_t, 0x30> block{};
    const std::array<std::uint8_t, 3> coordinates{5, 9, 3};
    const std::array<std::uint8_t, 11> generated{1, 2, 3, 4, 5, 6, 7, 8, 9, 0x10, 0};
    auto stored = generated;
    stored[9] |= 4;
    put(level, 0x148, geometry_address);
    put(tile, 0x90, selected.coordinates);
    put(tile, 0xa0, level_address);
    put(tile, 0xa8, block_table);
    put(geometry, 0x14, std::uint32_t{4});
    put(geometry, 0x18, std::uint32_t{3});
    put(geometry, 0x30, std::uint32_t{27});
    put(geometry, 0x34, std::uint32_t{64});
    put(block, 0, cell_table);
    put(block, 0x10, tile_address);
    put(block, 0x1c, std::array<std::uint8_t, 3>{4, 8, 0});
    const NativeNavigationCacheRefreshCopy copy{
        selected.level_generation,
        {0x217e599, 0x2179d8d, level_address, provider_address, image + 0x3ce2390, sample_address,
         {image + 0x70dbfe0, provider_slot}, {image + 0x70ddac8, owner_slot},
         {provider_address, provider_type}, {sample_address, generated}},
        sample_address,
        {0x217e6a7, block_address, coordinates_address, 0},
        {0x217e6c8, block_address, coordinates_address, cell_address},
        {0x217e7bd, block_address, coordinates_address, 1},
        {level_address, level}, {tile_address, tile}, {geometry_address, geometry},
        {block_address, block}, {coordinates_address, coordinates}, {cell_address, stored},
        {sample_address, generated}, stored
    };
    require(matches_native_navigation_cache_refresh(selected, copy), "matching navigation cache refresh refused");
    auto wrong = copy;
    wrong.generation.provider_target = image + 0x3ce6f90;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "column provider admitted as voxel provider");
    wrong = copy;
    wrong.generation.level_argument++;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "different provider level admitted");
    put(owner_slot, 0, provider_address + 8);
    require(!matches_native_navigation_cache_refresh(selected, copy), "different published owner admitted");
    put(owner_slot, 0, provider_address);
    put(provider_slot, 0, provider_address + 8);
    require(!matches_native_navigation_cache_refresh(selected, copy), "different published provider admitted");
    put(provider_slot, 0, provider_address);
    wrong = copy;
    wrong.write_sample_argument++;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "different writer sample buffer admitted");
    auto changed_sample = generated;
    changed_sample[0]++;
    wrong = copy;
    wrong.generated.bytes = changed_sample;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "changed sample between calls admitted");
    wrong = copy;
    wrong.miss.result = 1;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "cache hit admitted as a refresh");
    wrong = copy;
    wrong.level_generation++;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "reused navigation level admitted");
    wrong = copy;
    wrong.read.coordinate_argument++;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "different reread coordinates admitted");
    wrong = copy;
    wrong.cell.address += 11;
    wrong.write.result = wrong.cell.address;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "different written cell admitted");
    wrong = copy;
    wrong.returned[0]++;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "different returned sample admitted");
    wrong = copy;
    changed_sample = generated;
    changed_sample[9] = 0x80;
    wrong.generation.sample.bytes = changed_sample;
    wrong.generated.bytes = changed_sample;
    require(!matches_native_navigation_cache_refresh(selected, wrong), "unclassified generation admitted");
    put(geometry, 0x34, std::uint32_t{23});
    require(!matches_native_navigation_cache_refresh(selected, copy), "out-of-range cell admitted");
    put(geometry, 0x34, std::uint32_t{64});

    auto before_block = block;
    auto after_block = block;
    put(before_block, 0x18, std::uint32_t{7});
    put(after_block, 0x18, std::uint32_t{6});
    before_block[0x29] = 1;
    auto before_cell = stored;
    before_cell[9] |= 0x40;
    std::array<std::uint8_t, 11> after_cell{};
    std::fill_n(after_cell.begin(), 9, std::uint8_t{0xfe});
    constexpr auto reset_coordinates = coordinates_address + 0x100;
    const NativeNavigationCacheResetCopy reset{
        level_address, tile_address, selected.level_generation,
        {0x217def3, block_address, reset_coordinates, 1}, {reset_coordinates, coordinates}, true,
        {{block_address, before_block}, {cell_address, before_cell}, 38, 281},
        {{block_address, after_block}, {cell_address, after_cell}, 37, 280},
    };
    require(matches_native_navigation_cache_reset(selected, reset, copy), "retained single-cell reset refused");
    auto wrong_reset = reset;
    wrong_reset.level_generation++;
    require(!matches_native_navigation_cache_reset(selected, wrong_reset, copy), "prior level lifetime admitted");
    wrong_reset = reset;
    wrong_reset.clear.return_rva = 0x217de91;
    require(!matches_native_navigation_cache_reset(selected, wrong_reset, copy), "column clear admitted");
    wrong_reset = reset;
    wrong_reset.after.cell.address += 11;
    require(!matches_native_navigation_cache_reset(selected, wrong_reset, copy), "different cleared cell admitted");
    wrong_reset = reset;
    auto other_coordinates = coordinates;
    other_coordinates[2]--;
    wrong_reset.coordinates.bytes = other_coordinates;
    require(!matches_native_navigation_cache_reset(selected, wrong_reset, copy), "different reset coordinates admitted");
    wrong_reset = reset;
    wrong_reset.after.tile_occupancy--;
    require(!matches_native_navigation_cache_reset(selected, wrong_reset, copy), "multiple cleared cells admitted");
    before_cell[9] &= 0xbf;
    require(!matches_native_navigation_cache_reset(selected, reset, copy), "filtered classification admitted");
    auto unfiltered = reset;
    unfiltered.require_flag_0x40 = false;
    require(matches_native_navigation_cache_reset(selected, unfiltered, copy), "unfiltered reset refused");
    after_cell[9] = 1;
    require(!matches_native_navigation_cache_reset(selected, unfiltered, copy), "still-classified cell admitted");
    after_cell[9] = 0;
    put(before_block, 0x18, std::uint32_t{1});
    put(after_block, 0x18, std::uint32_t{0});
    require(!matches_native_navigation_cache_reset(selected, unfiltered, copy), "emptied block admitted");
}

struct WaterSourceFixture {
    std::array<std::uint8_t, 0x21c> scene{};
    std::array<std::uint8_t, 16> list{};
    std::array<std::uint8_t, 0x170> mesh{};
    std::array<std::uint8_t, 0x1e0> parent{};
    std::array<std::uint8_t, 16> weak{};
    std::array<std::uint8_t, 8> string_data{};
    std::array<std::uint8_t, 64> path{};
    std::array<std::uint8_t, 8> parent_string{};
    std::array<std::uint8_t, 64> parent_path{};
    NativeWaterSourceCopy copy{
        0x140000000, 0x3df53e4, 21, 7,
        {0x110000, scene}, {0x120000, list}, {0x130000, mesh},
        {0x140000, weak}, {0x150000, string_data}, {0x160000, path}
    };

    RetainedPamiCopy retained{
        {0x180028, copy.resource_generation},
        {0x180000, parent}, {0x190000, parent_string}, {0x1a0000, parent_path}
    };

    explicit WaterSourceFixture(const AuthoredWaterIdentity& authored)
    {
        put(scene, 0x0, copy.image_base + 0x590d1b8);
        put(scene, 0x200, authored.scene_uuid);
        put(scene, 0x210, copy.component_list.address);
        put(scene, 0x218, std::uint32_t{2});
        put(list, 0, std::uint64_t{0x170000});
        put(list, 8, copy.mesh.address);
        put(mesh, 0, copy.image_base + 0x601c330);
        put(mesh, 0x60, copy.mesh_scene_link.address);
        put(mesh, 0x138, copy.image_base + 0x6015150);
        put(mesh, 0x160, copy.path_string.address);
        put(mesh, 0x168, retained.resource.header);
        put(parent, 0, copy.image_base + 0x6096520);
        put(parent, 0x28, copy.image_base + 0x6096508);
        put(parent, 0x1d8, retained.path_string.address);
        put(parent_string, 0, retained.path_text.address);
        parent[0x58] = 5;
        put(weak, 8, copy.scene.address + 0x28);
        put(string_data, 0, copy.path_text.address);
        require(authored.pami_path.size() < path.size(), "fixture path is too long");
        std::memcpy(path.data(), authored.pami_path.data(), authored.pami_path.size());
        parent_path = path;
    }

    void verify_scene_lifetime()
    {
        std::array<std::uint8_t, 0x10> owner_link{};
        std::array<std::uint8_t, 0x16> owner_header{};
        const NativeWaterSceneOwnerCopy owner{copy.scene, {0x1e0000, owner_link}, {0x1f0028, owner_header}};
        put(scene, 0x78, owner.link.address);
        put(owner_link, 8, owner.header.address);
        const auto scene_address = copy.scene.address;
        const auto destination = scene_address + 0x78;
        constexpr std::uint64_t stack = 0xa10000;
        const NativeWaterSceneBoundary store{water_scene_owner_store, stack, scene_address};
        const NativeWaterSceneBoundary owner_retained{water_scene_owner_retained, stack, scene_address};
        const NativeWaterSceneBoundary removed{water_scene_remove, stack, scene_address};
        const NativeWaterSceneBoundary destroyed{water_scene_destroy, stack, scene_address};

        std::array<NativeWaterSceneLifetimeTrace::Slot, 2> scene_slots{};
        NativeWaterSceneLifetimeTrace trace(copy.image_base, scene_slots);
        require(!trace.complete(owner_retained, owner), "Scene continuation without a store admitted");
        require(!trace.begin(store, destination + 8, owner.link.address), "wrong Scene owner slot admitted");
        require(trace.begin(store, destination, owner.link.address), "Scene owner store refused");
        require(!trace.complete({owner_retained.rva, stack + 8, scene_address}, owner), "different owner assignment frame admitted");
        require(!trace.complete(owner_retained, owner), "consumed owner assignment reused");

        require(trace.begin(store, destination, owner.link.address), "Scene retry refused");
        require(trace.complete(owner_retained, owner) && trace.active_generation(scene_address) == 1, "Scene lifetime was not issued");
        const auto first = trace.current(1, copy, owner.link, owner.header);
        require(first && first->scene_generation == 1 && first->resource == retained.resource,
                "Scene generation did not flow through named PAMI source decoding");
        require(!trace.current(copy.scene_generation, copy, owner.link, owner.header), "caller Scene generation admitted");
        std::array<PamiResourceLifetime, 2> pami_slots{};
        NativeWaterPamiLifetimeTrace pami(copy.image_base, pami_slots);
        auto selected_resource = retained;
        auto selector_copy = copy;
        selector_copy.initialization_return_rva = 0;
        const NativeWaterMeshSelectorReturn selector{0x36e3d31, copy.mesh.address};
        const auto observe_source = [&](NativeWaterMeshSelectorReturn event) {
            return trace.current_at_selector(1, event, selector_copy, owner.link, owner.header, pami, selected_resource);
        };
        require(!observe_source(selector), "an unobserved PAMI parent qualified the selected Mesh");
        const auto parent_address = retained.parent.address;
        require(pami.constructed(water_pami_constructed, parent_address, retained.parent),
                "the typed PAMI parent did not establish a lifetime");
        const auto resource = pami.sample(retained.resource.header);
        require(resource && resource->generation == 1, "the retained PAMI generation was not sampled");
        selected_resource.resource = *resource;
        const auto at_selector = observe_source(selector);
        require(at_selector && at_selector->resource == *resource && at_selector->scene_generation == first->scene_generation,
                "current Scene and PAMI were not joined before native attachment initialization returned");
        require(!observe_source({selector.rva, selector.mesh + 8}), "another Mesh supplied the current Scene");
        require(!observe_source({0x36e3d2c, selector.mesh}), "selector call entry admitted as a completed selection");
        parent[0x58] = 4;
        require(!observe_source(selector), "unready retained PAMI was admitted");
        parent[0x58] = 5;
        const auto path_byte = at_selector->pami_path.size() - 6;
        const auto original = parent_path[path_byte];
        parent_path[path_byte] = original == '0' ? '1' : '0';
        require(!observe_source(selector), "different ready PAMI path matched the Mesh");
        parent_path[path_byte] = original;
        require(pami.retire(water_pami_destroy, parent_address) && !observe_source(selector),
                "retired PAMI remained available to a current Scene");
        require(pami.constructed(water_pami_constructed, parent_address, retained.parent)
                && !observe_source(selector), "same-address PAMI reused the earlier generation");
        const auto reused_resource = pami.sample(retained.resource.header);
        require(reused_resource && reused_resource->generation == 2, "reconstructed PAMI lacked a new generation");
        selected_resource.resource = *reused_resource;
        require(observe_source(selector).has_value(), "fresh PAMI generation refused after reuse");
        auto second_parent = retained.parent;
        second_parent.address += 0x1000;
        auto overflow_parent = second_parent;
        overflow_parent.address += 0x1000;
        require(pami.constructed(water_pami_constructed, second_parent.address, second_parent)
                && !pami.constructed(water_pami_constructed, overflow_parent.address, overflow_parent)
                && !pami.sample(overflow_parent.address + 0x28)
                && observe_source(selector).has_value(), "full parent storage invalidated existing or issued an untracked lifetime");
        pami.report_loss();
        require(!observe_source(selector) && !pami.sample(second_parent.address + 0x28),
                "lost parent events left resource generations usable");
        owner_header[0x15] = 1;
        require(!trace.current(1, copy, owner.link, owner.header), "retired stream owner admitted");
        owner_header[0x15] = 0;
        require(!trace.retire({removed.rva, stack, scene_address + 8}), "unrelated Scene retired the active Scene");
        require(trace.retire(removed) && !trace.current(1, copy, owner.link, owner.header), "Scene removal kept a stale lease");

        require(trace.begin(store, destination, owner.link.address) && trace.complete(owner_retained, owner)
                && trace.active_generation(scene_address) == 2, "same-address Scene did not receive a fresh generation");
        require(!trace.current(1, copy, owner.link, owner.header), "previous generation survived Scene reuse");
        require(!trace.begin(store, destination, 0) && !trace.active_generation(scene_address), "cleared owner retained a generation");
        require(trace.begin(store, destination, owner.link.address) && trace.complete(owner_retained, owner)
                && trace.active_generation(scene_address) == 3, "reassigned owner did not issue a fresh generation");
        require(trace.retire(destroyed) && !trace.active_generation(scene_address), "Scene destructor kept the generation");
        require(trace.begin(store, destination, owner.link.address)
                && !trace.begin(store, destination, owner.link.address) && !trace.complete(owner_retained, owner),
                "reentered Scene assignment was not discarded");
        require(trace.begin(store, destination, owner.link.address) && trace.complete(owner_retained, owner),
                "fresh owner after a failed assignment refused");
        trace.report_loss();
        require(!trace.current(4, copy, owner.link, owner.header), "lost Scene observation kept its source");

        const auto other = scene_address + 0x400;
        const auto excess = scene_address + 0x800;
        auto other_owner = owner;
        other_owner.scene.address = other;
        const NativeWaterSceneBoundary first_store{store.rva, stack, scene_address, 11};
        const NativeWaterSceneBoundary other_store{store.rva, stack, other, 22};
        const NativeWaterSceneBoundary first_ready{owner_retained.rva, stack, scene_address, 11};
        const NativeWaterSceneBoundary other_ready{owner_retained.rva, stack, other, 22};
        require(trace.begin(first_store, destination, owner.link.address)
                && trace.begin(other_store, other + 0x78, owner.link.address)
                && !trace.begin({store.rva, stack, excess, 33}, excess + 0x78, owner.link.address)
                && !trace.complete({other_ready.rva, stack, other, 11}, other_owner)
                && trace.complete(first_ready, owner),
                "interleaved assignments were confused, evicted, or completed on the wrong thread");
        require(trace.begin(other_store, other + 0x78, owner.link.address) && trace.complete(other_ready, other_owner),
                "the second Scene could not publish an independent owner");
        const auto first_generation = trace.active_generation(scene_address);
        const auto other_generation = trace.active_generation(other);
        require(first_generation && other_generation && *first_generation != *other_generation
                && trace.current(*first_generation, copy, owner.link, owner.header),
                "a second Scene replaced the first Scene's current source");
        require(trace.retire(removed) && !trace.active_generation(scene_address)
                && trace.active_generation(other) == other_generation
                && trace.begin(first_store, destination, owner.link.address) && trace.complete(first_ready, owner)
                && trace.active_generation(scene_address) > other_generation
                && !trace.current(*first_generation, copy, owner.link, owner.header),
                "Scene address reuse or retirement changed an unrelated owner");
        put(scene, 0x78, std::uint64_t{0});
    }

    void verify_selector_provider()
    {
        constexpr std::uint64_t owner_link = 0x1e0000, owner_header = 0x1f0028, stack = 0xa10000;
        constexpr std::uint64_t cold_address = 0x1b0000, summer_address = 0x1c0000;
        constexpr std::uint64_t attachment_link = 0x1d0000;
        std::array<std::uint8_t, 0x250> mesh_bytes{};
        std::array<std::uint8_t, 0x30> cold{}, summer{};
        std::array<std::uint8_t, 0x10> scene_link{}, attachment_backlink{};
        std::array<std::uint8_t, 0x16> owner_bytes{};
        std::ranges::copy(mesh, mesh_bytes.begin());
        put(scene, 0x78, owner_link);
        put(scene_link, 8, owner_header);
        put(mesh_bytes, 0x240, cold_address);
        put(mesh_bytes, 0x248, summer_address);
        put(cold, 0, copy.image_base + 0x6094e38);
        put(summer, 0, copy.image_base + 0x6093528);
        cold[0x16] = summer[0x16] = 1;
        put(cold, 0x28, attachment_link);
        put(summer, 0x28, attachment_link);
        put(attachment_backlink, 8, copy.mesh.address + 0x28);

        const std::array memory{copy.scene, copy.component_list, CopiedNativeBytes{copy.mesh.address, mesh_bytes},
            copy.mesh_scene_link, copy.path_string, copy.path_text, retained.parent, retained.path_string,
            retained.path_text, CopiedNativeBytes{owner_link, scene_link}, CopiedNativeBytes{owner_header, owner_bytes},
            CopiedNativeBytes{cold_address, cold}, CopiedNativeBytes{summer_address, summer},
            CopiedNativeBytes{attachment_link, attachment_backlink}};
        struct Reader {
            std::span<const CopiedNativeBytes> memory;
            std::uint64_t watched = 0;
            std::uint64_t shortened = 0;
            unsigned attempts = 0;
            bool read_watched = false;
        } reader{memory};
        const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> dest) noexcept -> std::size_t {
            auto& data = *static_cast<Reader*>(context);
            ++data.attempts;
            data.read_watched |= address == data.watched;
            for (const auto& range : data.memory) {
                if (address < range.address || address - range.address > range.bytes.size()) {
                    continue;
                }
                const auto offset = static_cast<std::size_t>(address - range.address);
                if (dest.size() <= range.bytes.size() - offset) {
                    const auto count = dest.size() - (address == data.shortened);
                    std::ranges::copy(range.bytes.subspan(offset, count), dest.begin());
                    return count;
                }
            }
            return 0;
        };

        std::array<PamiResourceLifetime, 2> pami_slots{};
        NativeWaterPamiLifetimeTrace pami(copy.image_base, pami_slots);
        std::array<NativeWaterSceneLifetimeTrace::Slot, 2> scene_slots{};
        NativeWaterSceneLifetimeTrace trace(copy.image_base, scene_slots);
        NativeWaterMeshStorage storage{};
        const auto scene_address = copy.scene.address;
        const NativeWaterSceneBoundary store{water_scene_owner_store, stack, scene_address};
        const NativeWaterSceneBoundary ready{water_scene_owner_retained, stack, scene_address};
        const NativeWaterMeshSelectorReturn selected{water_mesh_update_selector_return, copy.mesh.address};
        const auto capture = [&] { return trace.capture_selector(selected, pami, read, &reader, storage); };
        require(!trace.capture_retained(ready, read, &reader) && reader.attempts == 0,
                "unpaired owner completion accessed native storage");
        require(trace.begin(store, scene_address + 0x78, owner_link)
                && !trace.capture_retained({ready.rva, ready.stack + 8, ready.scene}, read, &reader)
                && reader.attempts == 0 && !trace.capture_retained(ready, read, &reader),
                "a mismatched owner frame read or retained native storage");
        require(trace.begin(store, scene_address + 0x78, owner_link)
                && trace.capture_retained(ready, read, &reader) && trace.active_generation(scene_address) == 1,
                "the protected Scene assignment failed");
        reader.watched = retained.parent.address;
        require(!capture() && !reader.read_watched, "an untracked PAMI was dereferenced");
        require(pami.capture_constructed(water_pami_constructed, retained.parent.address, read, &reader),
                "the completed typed PAMI was not captured");

        put(list, 0, copy.mesh.address);
        reader.read_watched = false;
        require(!capture() && !reader.read_watched, "duplicate Mesh membership reached the PAMI");
        put(list, 0, std::uint64_t{0x170000});
        const auto copied = capture();
        const auto original_source = decode_native_water_source(copy);
        require(copied && original_source && copied->cold && copied->summer
                && copied->source.pami_path == original_source->pami_path
                && copied->source.resource.generation == 1 && copied->source.scene_generation == 1,
                "the source copy did not join the retained Scene, PAMI and both attachments");
        NativeWaterAttachmentLifetimeTrace primary(NativeWaterAttachmentRole::cold);
        NativeWaterAttachmentLifetimeTrace companion(NativeWaterAttachmentRole::summer);
        require(primary.select(copied->source, *copied->cold) && companion.select(copied->source, *copied->summer),
                "the current selector copy did not establish both attachment generations");

        NativeWaterAttachmentRegistration registration{water_scene_attachment_registration, selected.mesh,
                                                       scene_address, cold_address};
        const auto register_attachment = [&] {
            return trace.capture_registration(registration, pami, read, &reader, storage);
        };
        reader.watched = summer_address;
        reader.read_watched = false;
        const auto registered = register_attachment();
        const auto primary_before_registration = primary.observed();
        require(registered && registered->cold && !registered->summer && !reader.read_watched
                && primary.select(registered->source, *registered->cold) == primary_before_registration,
                "registration did not isolate and qualify the exact retained attachment");
        cold[0x16] = 0;
        require(!register_attachment(), "registration admitted a slot before its retained state");
        cold[0x16] = 1;
        registration.scene += 8;
        const auto before_wrong_scene = reader.attempts;
        require(!register_attachment() && reader.attempts == before_wrong_scene,
                "untracked registration Scene reached the Mesh reader");
        registration.scene = scene_address;
        registration.attachment += 8;
        require(!register_attachment(), "an attachment outside the Mesh slots was admitted");

        reader.watched = owner_header + 0x100;
        reader.read_watched = false;
        put(scene_link, 8, reader.watched);
        require(!capture() && !reader.read_watched, "a replaced Scene header was dereferenced");
        put(scene_link, 8, owner_header);
        reader.shortened = cold_address;
        const auto partial = capture();
        require(partial && !partial->cold && partial->summer, "a short slot read suppressed the valid companion");
        reader.shortened = retained.path_text.address + 6;
        require(!capture(), "a short retained string read qualified the selector");
        reader.shortened = 0;
        require(pami.retire(water_pami_destroy, retained.parent.address) && !capture(),
                "retired PAMI was admitted");
        require(pami.capture_constructed(water_pami_constructed, retained.parent.address, read, &reader),
                "the reused PAMI was not captured");
        const auto reused = capture();
        require(reused && reused->source.resource.generation == 2, "reused PAMI kept its old generation");
        reader.shortened = retained.parent.address;
        require(!pami.capture_constructed(water_pami_constructed, retained.parent.address, read, &reader)
                && !capture(), "a failed replacement preserved the old PAMI generation");
        reader.watched = scene_address;
        reader.read_watched = false;
        require(trace.retire({water_scene_remove, stack, scene_address}) && !capture() && !reader.read_watched,
                "retired Scene storage was read by a later selector");
        put(scene, 0x78, std::uint64_t{0});
    }

    void verify_attachment_lifetimes(ObservedWaterSource source, NativeWaterAttachmentCopy primary,
                                     NativeWaterAttachmentCopy companion, std::array<std::uint8_t, 0x1b8>& cold)
    {
        NativeWaterAttachmentLifetimeTrace primary_trace(NativeWaterAttachmentRole::cold);
        NativeWaterAttachmentLifetimeTrace companion_trace(NativeWaterAttachmentRole::summer);
        require(!primary_trace.current(source, primary), "unobserved primary attachment admitted");
        const auto first = primary_trace.select(source, primary);
        const auto summer = companion_trace.select(source, companion);
        require(first && summer && first->generation == 1 && summer->generation == 1,
                "typed Mesh slots did not establish lifetimes");
        primary.attachment_generation = first->generation;
        companion.attachment_generation = summer->generation;
        require(primary_trace.current(source, primary) == first && companion_trace.current(source, companion) == summer,
                "fresh typed Mesh slots did not revalidate");
        require(primary_trace.select(source, primary) == first, "unchanged Mesh selection replaced the lifetime");
        require(!primary_trace.retire(water_summer_cleanup, first->address), "wrong attachment role retired the primary");
        require(!primary_trace.retire(water_mesh_release_primary, primary.mesh.address + 0x248),
                "companion slot retired the primary");

        constexpr std::uint64_t token = 0x340a921;
        put(cold, 0x1b0, token);
        const auto captured = match_native_water_token_write(*first,
            {0x3a03ba9, first->generation, 1, token, {first->address, cold}, {}});
        require(captured && captured->attachment == *first, "fresh token did not inherit the selected generation");
        require(primary_trace.retire(water_cold_cleanup, first->address)
                && !primary_trace.current(source, primary), "native cleanup left the prior token lifetime usable");
        const auto reused = primary_trace.select(source, primary);
        require(reused && reused->generation == 2 && !primary_trace.current(source, primary),
                "the same address reused a retired primary generation");
        require(!match_native_water_token_write(*reused,
            {0x3a03ba9, first->generation, 1, token, {first->address, cold}, {}}),
                "retired token store was matched to a new generation");
        require(companion_trace.retire(water_mesh_release_companion, companion.mesh.address + 0x248)
                && !companion_trace.current(source, companion), "companion release kept its generation");
        require(companion_trace.select(source, companion).has_value()
                && companion_trace.retire(water_summer_destroy, companion.attachment.address),
                "typed destructor did not retire the companion");

        ++source.scene_generation;
        primary.scene_generation = source.scene_generation;
        require(!primary_trace.current(source, primary), "earlier Scene supplied the current attachment");
        const auto moved_scene = primary_trace.select(source, primary);
        require(moved_scene && moved_scene->generation == 3, "new Scene did not mint a fresh attachment");
        ++source.resource.generation;
        primary.resource_generation = source.resource.generation;
        const auto new_resource = primary_trace.select(source, primary);
        require(new_resource && new_resource->generation == 4, "new PAMI generation retained the old attachment generation");
        require(primary_trace.retire(water_mesh_destroy, primary.mesh.address) && !primary_trace.active_generation(),
                "Mesh destructor kept an attachment");
        require(primary_trace.select(source, primary).has_value(), "fresh selection after destruction failed");
        primary.observation_rva = 0;
        require(!primary_trace.select(source, primary) && !primary_trace.active_generation(),
                "unqualified selection kept an active attachment");
        put(cold, 0x1b0, std::numeric_limits<std::uint64_t>::max());
    }

    void verify_attachment_selection(const AuthoredWaterAsset& asset, const DeliveredWaterAsset& delivery)
    {
        std::array<std::uint8_t, 0x250> selected_mesh{};
        std::array<std::uint8_t, 0x1b8> cold{};
        std::array<std::uint8_t, 0x1c8> summer{};
        std::array<std::uint8_t, 0x10> owner_link{};
        auto selected = NativeWaterAttachmentCopy{
            0x36e37f9, copy.scene_generation, copy.resource_generation, 32,
            {copy.mesh.address, selected_mesh}, copy.mesh_scene_link,
            {0x1b0000, cold}, {0x1d0000, owner_link}
        };
        auto companion = selected;
        companion.observation_rva = 0x36e3d31;
        companion.attachment_generation = 33;
        companion.attachment = {0x1c0000, summer};
        std::ranges::copy(mesh, selected_mesh.begin());
        put(selected_mesh, 0x240, selected.attachment.address);
        put(selected_mesh, 0x248, companion.attachment.address);
        put(owner_link, 8, copy.mesh.address + 0x28);
        put(cold, 0, copy.image_base + 0x6094e38);
        put(summer, 0, copy.image_base + 0x6093528);
        put(cold, 0x28, selected.attachment_mesh_link.address);
        put(summer, 0x28, companion.attachment_mesh_link.address);
        cold[0x16] = summer[0x16] = 1;
        const auto source = decode_native_water_source(copy);
        require(source.has_value(), "attachment fixture source did not decode");
        const auto cold_identity = match_native_water_attachment(*source, selected);
        const auto summer_identity = match_native_water_attachment(*source, companion);
        require(cold_identity && cold_identity->role == NativeWaterAttachmentRole::cold,
                "typed primary slot was refused");
        require(summer_identity && summer_identity->role == NativeWaterAttachmentRole::summer,
                "typed companion slot was refused");
        verify_attachment_lifetimes(*source, selected, companion, cold);
        verify_token_writes(*source, asset, delivery, *cold_identity, *summer_identity, cold, summer);

        auto invalid = selected;
        invalid.observation_rva = 0x36e4548;
        require(!match_native_water_attachment(*source, invalid), "constructor return alone admitted");
        invalid = selected;
        invalid.scene_generation--;
        require(!match_native_water_attachment(*source, invalid), "stale attachment Scene lifetime admitted");
        invalid = selected;
        invalid.resource_generation--;
        require(!match_native_water_attachment(*source, invalid), "stale attachment PAMI lifetime admitted");
        invalid = selected;
        invalid.attachment_generation = 0;
        require(!match_native_water_attachment(*source, invalid), "untracked attachment lifetime admitted");
        invalid = selected;
        invalid.mesh.address++;
        require(!match_native_water_attachment(*source, invalid), "other attachment Mesh admitted");
        invalid = selected;
        invalid.mesh.bytes = invalid.mesh.bytes.first(0x249);
        require(!match_native_water_attachment(*source, invalid), "truncated attachment slots admitted");
        put(owner_link, 8, copy.mesh.address + 0x30);
        require(!match_native_water_attachment(*source, selected), "attachment with another Mesh backlink admitted");
        put(owner_link, 8, copy.mesh.address + 0x28);
        put(weak, 8, copy.scene.address + 0x30);
        require(!match_native_water_attachment(*source, selected), "Mesh with another Scene backlink admitted");
        put(weak, 8, copy.scene.address + 0x28);
        put(selected_mesh, 0x168, retained.resource.header + 8);
        require(!match_native_water_attachment(*source, selected), "different retained PAMI header admitted");
        put(selected_mesh, 0x168, retained.resource.header);
        put(cold, 0, copy.image_base + 0x6092860);
        require(!match_native_water_attachment(*source, selected), "base attachment type admitted");
        put(cold, 0, copy.image_base + 0x6093528);
        require(!match_native_water_attachment(*source, selected), "companion type in primary slot admitted");
        put(cold, 0, copy.image_base + 0x6094e38);
        put(selected_mesh, 0x248, selected.attachment.address);
        require(!match_native_water_attachment(*source, selected), "same attachment in both slots admitted");
        put(selected_mesh, 0x248, companion.attachment.address);
        cold[0x16] = 0;
        require(!match_native_water_attachment(*source, selected), "attachment without selector retain flag admitted");
    }

    void verify_token_writes(const ObservedWaterSource& source, const AuthoredWaterAsset& asset,
                             const DeliveredWaterAsset& delivery, const ObservedWaterAttachment& cold_identity,
                             const ObservedWaterAttachment& summer_identity,
                             std::array<std::uint8_t, 0x1b8>& cold, std::array<std::uint8_t, 0x1c8>& summer)
    {
        constexpr std::uint64_t cold_token = 0x340a921;
        constexpr std::uint64_t summer_token = 0x440a922;
        constexpr std::uint64_t invalid_token = std::numeric_limits<std::uint64_t>::max();
        constexpr std::uint64_t native_entries = 0x230000;
        std::array<std::uint8_t, 8> appended{};
        put(cold, 0x1b0, cold_token);
        put(summer, 0x1b8, native_entries);
        put(summer, 0x1c0, std::uint32_t{2});
        put(summer, 0x1c4, std::uint32_t{4});
        put(appended, 0, summer_token);
        auto scalar = NativeWaterTokenWriteCopy{
            0x3a03ba9, cold_identity.generation, 1, cold_token, {cold_identity.address, cold}, {}
        };
        const auto entry = NativeWaterTokenWriteCopy{
            0x3a316f4, summer_identity.generation, 2, summer_token,
            {summer_identity.address, summer}, {native_entries + 8, appended}
        };
        const auto scalar_token = match_native_water_token_write(cold_identity, scalar);
        require(scalar_token && scalar_token->token == cold_token, "primary Cold token write was refused");
        scalar.executed_store_rva = 0x3a04143;
        const auto alternate_token = match_native_water_token_write(cold_identity, scalar);
        require(alternate_token && alternate_token->token == cold_token, "alternate Cold token write was refused");
        const auto appended_token = match_native_water_token_write(summer_identity, entry);
        require(appended_token && appended_token->token == summer_token,
                "Summer append with an earlier token was refused");
        verify_retirement(*scalar_token, *appended_token, scalar.attachment, entry.attachment);
        verify_membership(*scalar_token, scalar, source, asset, delivery);
        verify_membership(*appended_token, entry, source, asset, delivery);

        auto invalid = scalar;
        invalid.executed_store_rva = 0x3a0414a;
        require(!match_native_water_token_write(cold_identity, invalid), "bypassable continuation admitted");
        invalid = scalar;
        invalid.creation_id = 0;
        require(!match_native_water_token_write(cold_identity, invalid), "untracked factory invocation admitted");
        invalid = scalar;
        invalid.factory_result++;
        require(!match_native_water_token_write(cold_identity, invalid), "wrong factory result admitted");
        invalid = scalar;
        invalid.attachment.address++;
        require(!match_native_water_token_write(cold_identity, invalid), "unrelated token attachment admitted");
        invalid = scalar;
        invalid.attachment_generation--;
        require(!match_native_water_token_write(cold_identity, invalid), "reused attachment address admitted");
        put(cold, 0x1b0, invalid_token);
        invalid = scalar;
        invalid.factory_result = invalid_token;
        require(!match_native_water_token_write(cold_identity, invalid), "Cold invalid sentinel admitted");

        invalid = entry;
        invalid.appended_token.address = native_entries;
        require(!match_native_water_token_write(summer_identity, invalid), "earlier Summer entry admitted");
        invalid = entry;
        invalid.attachment.bytes = invalid.attachment.bytes.first(0x1c4);
        require(!match_native_water_token_write(summer_identity, invalid), "truncated Summer container admitted");
        invalid = entry;
        invalid.appended_token.bytes = invalid.appended_token.bytes.first(7);
        require(!match_native_water_token_write(summer_identity, invalid), "truncated Summer entry admitted");
        put(summer, 0x1c0, std::uint32_t{0});
        require(!match_native_water_token_write(summer_identity, entry), "empty Summer container admitted");
        put(summer, 0x1c0, std::uint32_t{5});
        require(!match_native_water_token_write(summer_identity, entry), "count beyond capacity admitted");
        put(summer, 0x1c0, std::uint32_t{2});
        put(summer, 0x1b8, invalid_token - 7);
        require(!match_native_water_token_write(summer_identity, entry), "overflowing Summer address admitted");
        put(summer, 0x1b8, native_entries);
        put(summer, 0, summer_identity.image_base + 0x6094e38);
        require(!match_native_water_token_write(summer_identity, entry), "changed concrete attachment type admitted");
        put(summer, 0, summer_identity.image_base + 0x6093528);
        put(appended, 0, invalid_token);
        invalid = entry;
        invalid.factory_result = invalid_token;
        require(!match_native_water_token_write(summer_identity, invalid), "Summer invalid sentinel admitted");
    }

    void verify_queued_removal_forwarding(BoundNativeWaterToken token, const NativePhysicsWorldCopy& world,
                                          NativeWaterQueuedRemovalCopy command, NativeWaterQueuedRemovalScope scope,
                                          NativeRangeReader read, void* context) const
    {
        constexpr std::uint32_t handle = 0x1200002c;
        constexpr std::uint64_t page_address = 0x340000;
        constexpr std::uint64_t row_address = page_address + 0x180;
        token.token.token = (std::uint64_t{1} << 63) | handle;
        std::array<std::uint8_t, 0x20> record{};
        std::ranges::copy(command.record.bytes.first(record.size()), record.begin());
        put(record, 8, token.token.token);
        command.record.bytes = record;
        std::array<std::uint8_t, 8> page{};
        put(page, 0, page_address);
        std::array<std::uint8_t, 0x8d> before{};
        put(before, 0x50, handle);
        before[0x54] = 2;
        before[0x8c] = 5;
        auto after = before;
        after[0x8c] = 0;
        const NativeWaterMembershipSnapshot initial{{}, {}, {0x330008, page}, {row_address, before}};
        NativeWaterMembershipSnapshot returned = initial;
        returned.body.bytes = after;
        NativeWaterQueuedRemovalTrace trace;
        const auto begin = [&] { return trace.begin(token, world, command, scope, initial, read, context); };
        const auto finish = [&] { return trace.finish(token, world, command, scope, returned, read, context); };

        require(!finish() && begin() && finish() == ObservedNativeWaterRow{row_address, handle},
                "ordinary forwarding did not observe the same row become inactive");
        require(!finish(), "queued forwarding result was used twice");
        after[0x8c] = 1;
        require(begin() && !finish(), "still-active row was reported deactivated");
        after[0x8c] = 0;
        after[0x54] = 0;
        require(begin() && !finish(), "retired row was reported as present and inactive");
        after[0x54] = 2;
        put(after, 0x50, handle ^ 0x01000000u);
        require(begin() && !finish(), "reused row was reported deactivated");
        put(after, 0x50, handle);

        require(begin(), "queued forwarding entry was refused");
        auto replacement = token;
        ++replacement.token.creation_id;
        require(!trace.finish(replacement, world, command, scope, returned, read, context) && !finish(),
                "forwarding accepted a replaced attachment token");
        require(begin(), "queued forwarding entry could not be reused after rejection");
        auto wrong_scope = scope;
        ++wrong_scope.return_slot;
        require(!trace.finish(token, world, command, wrong_scope, returned, read, context) && !finish(),
                "forwarding accepted a different native frame");
        require(begin(), "queued forwarding entry could not be reused after frame rejection");
        auto next_command = command;
        next_command.record.address += 0x20;
        next_command.token_argument += 0x20;
        require(!trace.finish(token, world, next_command, scope, returned, read, context) && !finish(),
                "forwarding accepted another record for the same token");
        require(begin(), "queued forwarding entry could not be reused after command rejection");
        put(page, 0, page_address + 0x1000);
        returned.body.address += 0x1000;
        require(!finish(), "forwarding accepted a moved body page");
        put(page, 0, page_address);
        returned.body.address = row_address;
        require(begin() && !begin() && !finish(), "overlapping queued forwarding calls admitted a result");
        require(begin(), "queued forwarding entry could not be reused after overlap");
        trace.report_loss();
        require(!finish(), "queued forwarding reported a result after observation loss");
    }

    void verify_queued_removal_scope(const BoundNativeWaterToken& token, NativePhysicsWorldCopy world,
                                     const NativeWaterQueuedRemovalCopy& command) const
    {
        constexpr std::uint64_t stack = 0x910000, tls_vector = 0x920000, tls = 0x930000;
        constexpr std::uint64_t owner = 0x940000;
        const auto image = token.token.attachment.image_base;
        std::array<std::uint8_t, 0x128> world_bytes{};
        std::ranges::copy(world.world.bytes.first(world_bytes.size()), world_bytes.begin());
        world.world.bytes = world_bytes;
        put(world_bytes, 8, std::uint64_t{0x950000});
        put(world_bytes, 0x10, std::uint64_t{2});
        std::array values{
            std::pair{stack, image + 0x452a121},
            std::pair{stack + 0xe0, image + 0x34ed787},
            std::pair{stack + 0x460, image + 0x3cec5a1},
            std::pair{stack + 0x6e0, std::uint64_t{0xe5}},
            std::pair{tls_vector, tls},
            std::pair{tls + 0xfa4b0, std::uint64_t{0}},
            std::pair{stack + 0x430, owner},
            std::pair{image + 0x70ddac8, owner},
            std::pair{owner, image + 0x60e16a0},
            std::pair{owner + 0x340, world.context.address},
            std::pair{image + 0x70dc2f0, world.context.address},
            std::pair{world.context.address + 0x60, world.world.address}
        };
        const auto read = [](void* context, std::uint64_t at, std::span<std::uint8_t> bytes) noexcept -> std::size_t {
            const auto& ranges = *static_cast<decltype(values)*>(context);
            const auto found = std::ranges::find_if(ranges, [at](const auto& entry) { return entry.first == at; });
            if (found == ranges.end() || bytes.size() > sizeof(found->second)) {
                return 0;
            }
            std::memcpy(bytes.data(), &found->second, bytes.size());
            return bytes.size();
        };
        const auto matches = [&] {
            return matches_native_water_queued_removal_scope(token, world, command, {stack, tls_vector},
                                                            read, &values);
        };
        require(matches(), "default queued removal under the owner gate was refused");
        for (auto& [address, contents] : values) {
            const auto saved_address = address;
            ++address;
            require(!matches(), "queued removal accepted a missing native scope range");
            address = saved_address;
            const auto saved_contents = contents;
            ++contents;
            require(!matches(), "queued removal accepted a changed native scope value");
            contents = saved_contents;
        }
        // Teardown drives the same manager with mode zero from a different return.
        values[2].second = image + 0x3ce976e;
        require(!matches(), "teardown manager call admitted as an ordinary queue update");
        values[2].second = image + 0x3cec5a1;
        values[3].second = 0x61;
        require(!matches(), "inherited outer lock admitted as fresh exclusive ownership");
        values[3].second = 0xe5;
        put(world_bytes, 0x10, std::uint64_t{0});
        require(!matches(), "world without a positive reference count was accepted");
        put(world_bytes, 0x10, std::uint64_t{2});
        put(world_bytes, 8, std::uint64_t{0});
        require(!matches(), "world with reference counting disabled was accepted");
        put(world_bytes, 8, std::uint64_t{0x950000});
        verify_queued_removal_forwarding(token, world, command, {stack, tls_vector}, read, &values);
    }

    void verify_queued_removal(const BoundNativeWaterToken& token, const NativePhysicsWorldCopy& world) const
    {
        constexpr std::uint64_t record_address = 0x370000;
        std::array<std::uint8_t, 0x20> record{};
        put(record, 0, std::uint32_t{0x02000020});
        put(record, 4, std::uint16_t{3});
        put(record, 8, token.token.token);
        NativeWaterQueuedRemovalCopy command{
            0x452a11b, token.world + 0x18, token.token.attachment.image_base + 0x453db40,
            record_address + 8, 1, 0, {record_address, record}
        };
        const auto matches = [&](const auto& candidate) {
            return matches_native_water_queued_removal(token, world, candidate);
        };
        require(matches(command), "exact native queued removal was refused");
        verify_queued_removal_scope(token, world, command);
        command.lane = record[0x10] = 1;
        require(matches(command), "second native queued removal lane was refused");
        record[0x10] = 0;
        require(!matches(command), "unrelated native lane was accepted");
        command.lane = 0;

        auto wrong = command;
        wrong.target = token.token.attachment.image_base + 0x452aec0;
        require(!matches(wrong), "command-buffer writer was accepted as world removal");
        wrong = command;
        wrong.receiver += 0x8;
        require(!matches(wrong), "different world interface was accepted");
        wrong = command;
        ++wrong.token_count;
        require(!matches(wrong), "queued removal accepted a batch count other than one");
        wrong = command;
        wrong.token_argument -= 8;
        require(!matches(wrong), "queued removal accepted an unrelated token argument");
        wrong = command;
        wrong.record.bytes = wrong.record.bytes.first(0x1f);
        require(!matches(wrong), "incomplete queued removal record was accepted");
        put(record, 4, std::uint16_t{2});
        require(!matches(command), "other native command opcode was accepted");
        put(record, 4, std::uint16_t{3});
        put(record, 8, token.token.token ^ (std::uint64_t{1} << 45));
        require(!matches(command), "queued removal accepted a different full token");
        put(record, 8, token.token.token);
        auto recycled = world;
        ++recycled.generation;
        require(!matches_native_water_queued_removal(token, recycled, command),
                "queued removal was associated with a recycled world");
    }

    void verify_copied_membership(const BoundNativeWaterToken& indirect, const BoundNativeWaterToken& direct,
                                  const NativePhysicsWorldCopy& world, const NativeWaterMembershipCopy& active,
                                  std::array<std::uint8_t, 0xb8>& body, std::uint32_t handle) const
    {
        constexpr std::uint64_t bucket_table = 0x380000;
        constexpr std::uint64_t bucket_stride = 0x80;
        std::array<std::uint8_t, 0x14> resolver{};
        std::array<std::uint8_t, bucket_stride> home{};
        std::array<std::uint8_t, bucket_stride> spill{};
        put(resolver, 0, bucket_table);
        put(resolver, 8, std::uint64_t{3});
        put(resolver, 0x10, std::uint32_t{8});

        // Exact hash vectors for the Cold 0x340a921 and Summer 0x440a922 tokens.
        const bool cold = indirect.token.attachment.role == NativeWaterAttachmentRole::cold;
        const auto first_index = cold ? 3u : 0u;
        const auto tag = static_cast<std::uint8_t>(cold ? 0x54 : 0x2b);
        const auto key = indirect.token.token;
        home[0] = 1;
        home[2] = tag;
        home[10] = 1;
        put(home, 0x20, key ^ (std::uint64_t{1} << 48));
        put(home, 0x28, std::uint64_t{0xffffffffffffffff});
        spill[7] = tag;
        spill[15] = 0x81;
        put(spill, 0x70, key);
        put(spill, 0x78, (std::uint64_t{0xf00d} << 32) | handle);
        auto buckets = std::array{
            CopiedNativeBytes{bucket_table + first_index * bucket_stride, home},
            CopiedNativeBytes{bucket_table + ((first_index + 1) & 3u) * bucket_stride, spill},
        };
        const NativeWaterMembershipSnapshot copied{
            {world.world.address + 0x10e8, resolver}, buckets, active.page_pointer, active.body
        };
        const NativeWaterMembershipSnapshot direct_copy{{}, {}, active.page_pointer, active.body};
        const auto read = [&] { return read_copied_native_water_membership(indirect, copied, world); };
        require(read() == NativeWaterMembership::active, "indirect copied spill bucket did not match the active row");
        require(read_copied_native_water_membership(direct, direct_copy, world) == NativeWaterMembership::active,
                "direct copied handle did not match the active row");
        require(!read_copied_native_water_membership(direct, copied, world), "direct key accepted indirect lookup data");

        auto short_copy = copied;
        short_copy.buckets = short_copy.buckets.first(1);
        require(!read_copied_native_water_membership(indirect, short_copy, world),
                "partial probe prefix established membership");
        short_copy.resolver.address += 8;
        short_copy.buckets = copied.buckets;
        require(!read_copied_native_water_membership(indirect, short_copy, world),
                "foreign resolver established membership");
        auto wrong_generation = world;
        ++wrong_generation.generation;
        require(!read_copied_native_water_membership(indirect, copied, wrong_generation),
                "recycled world accepted copied membership");
        const auto original_bucket = buckets[1];
        buckets[1].address += bucket_stride;
        require(!read(), "skipped native bucket established membership");
        buckets[1] = original_bucket;
        buckets[1].bytes = buckets[1].bytes.first(0x7f);
        require(!read(), "truncated native bucket established membership");
        buckets[1] = original_bucket;

        home[0] = 0;
        require(!read(), "copied bucket beyond native stop established membership");
        home[0] = 0xcd;
        require(read() == NativeWaterMembership::active, "encoded native probe limit was refused");
        spill[15] = 0x80;
        require(!read(), "native occupied bit was bypassed");
        spill[15] = 0x81;
        spill[7] ^= 1;
        require(!read(), "wrong native hash tag was accepted");
        spill[7] = tag;

        put(home, 0x20, key);
        put(home, 0x28, static_cast<std::uint64_t>(handle) ^ 0x01000000);
        require(read() == NativeWaterMembership::absent, "later duplicate key overrode the native first match");
        put(home, 0x28, static_cast<std::uint64_t>(handle));
        require(read() == NativeWaterMembership::active, "matching home bucket was refused");
        put(home, 0x20, key ^ (std::uint64_t{1} << 48));

        body[0x8c] = 0;
        require(read() == NativeWaterMembership::present, "copied allocated but inactive row was refused");
        put(body, 0x50, handle ^ 0x01000000);
        require(read() == NativeWaterMembership::absent, "recycled body handle was accepted");
        put(body, 0x50, handle);
        body[0x8c] = 1;

        put(resolver, 0x10, std::uint32_t{64});
        require(!read(), "invalid native hash shift was accepted");
        put(resolver, 0x10, std::uint32_t{8});
        put(resolver, 0, std::uint64_t{0xffffffffffffffc0});
        require(!read(), "overflowing native bucket table was accepted");
    }

    BoundNativeWaterToken verify_factory_transport(const ObservedWaterToken& token, NativeWaterTokenWriteCopy write,
                                                     const NativePhysicsWorldCopy& world) const
    {
        const auto& selected = token.attachment;
        const auto image = selected.image_base;
        const bool cold = selected.role == NativeWaterAttachmentRole::cold;
        constexpr std::uint64_t root_stack = 0xa90000;
        const auto proxy_stack = root_stack - (cold ? 0x370 : 0x1c0);
        const auto world_stack = proxy_stack - 0x1d0;
        const auto proxy_output = proxy_stack + 0x1c8;
        const auto world_output = world_stack + 0x1e0;
        std::array<std::uint8_t, 8> proxy_caller{}, cold_caller{}, world_caller{}, token_value{};
        put(proxy_caller, 0, image + (cold ? 0x3a0356b : 0x3a316af));
        put(cold_caller, 0, image + write.executed_store_rva);
        put(world_caller, 0, image + water_factory_proxy_return);
        put(token_value, 0, token.token);
        const NativeWaterFactoryDispatch proxy{
            water_factory_proxy_call, proxy_stack, image + 0x6e90190, image + 0x35058f0, proxy_output,
            {proxy_stack + 0x1b8, proxy_caller}, {root_stack - 8, cold_caller},
        };
        const NativeWaterFactoryDispatch dispatch{
            water_factory_world_call, world_stack, world.world.address + 0x18, image + 0x4532c80, world_output,
            {proxy_stack - 8, world_caller}, {},
        };
        const NativeWaterFactoryResult created{
            water_factory_world_return, world_stack, world_output, {world_output, token_value},
        };
        const NativeWaterFactoryResult forwarded{
            water_factory_proxy_return, proxy_stack, 0, {proxy_output, token_value},
        };
        NativeWaterFactoryTrace trace(image);
        const NativeWaterWorldIdentity world_identity{world.world.address, world.generation};
        const auto root_call = cold ? write.executed_store_rva - 5 : water_summer_factory_call;
        const auto begin = [&](std::uint32_t rva) { return trace.begin(rva, root_stack, selected.address, selected); };
        const auto prepare = [&](std::uint32_t rva) {
            return begin(rva) && trace.dispatch_proxy(proxy) && trace.dispatch_world(dispatch, world_identity);
        };
        const auto receive_both = [&] { return trace.receive(created) && trace.receive(forwarded); };

        require(!trace.store(root_stack, selected, write, world_identity), "token store without a native factory call was admitted");
        auto wrong_proxy = proxy;
        wrong_proxy.target = image + 0x3509190;
        require(begin(root_call) && !trace.dispatch_proxy(wrong_proxy) && !trace.dispatch_proxy(proxy),
                "another proxy interface was accepted or its failed invocation was reused");
        wrong_proxy = proxy;
        wrong_proxy.caller_return.address += 8;
        require(begin(root_call) && !trace.dispatch_proxy(wrong_proxy), "another builder frame reached the factory");
        auto wrong_dispatch = dispatch;
        wrong_dispatch.receiver += 8;
        require(begin(root_call) && trace.dispatch_proxy(proxy) && !trace.dispatch_world(wrong_dispatch, world_identity),
                "an unrelated world receiver was admitted");
        auto wrong_return = created;
        wrong_return.returned_pointer += 8;
        require(prepare(root_call) && !trace.receive(wrong_return) && !trace.receive(created),
                "world output from a different slot was admitted");
        put(token_value, 0, std::numeric_limits<std::uint64_t>::max());
        require(prepare(root_call) && !trace.receive(created), "failed factory token advanced the trace");
        put(token_value, 0, token.token);
        require(prepare(root_call) && trace.receive(created), "typed world output was refused");
        put(token_value, 0, token.token + 1);
        require(!trace.receive(forwarded), "proxy forwarded another world token");
        put(token_value, 0, token.token);
        auto newer_world = world;
        ++newer_world.generation;
        require(prepare(root_call) && receive_both() && !trace.store(root_stack, selected, write, {world_identity.address, newer_world.generation}),
                "factory token survived same-address world replacement");
        auto newer_attachment = selected;
        ++newer_attachment.source.resource.generation;
        require(prepare(root_call) && receive_both() && !trace.store(root_stack, newer_attachment, write, world_identity),
                "factory token survived same-address PAMI replacement");
        require(prepare(root_call) && receive_both(), "factory trace did not recover after an invalid invocation");
        trace.report_loss();
        require(!trace.store(root_stack, selected, write, world_identity), "lost factory events admitted a token store");

        if (cold) {
            const auto original_rva = write.executed_store_rva;
            write.executed_store_rva = original_rva == 0x3a04143 ? 0x3a03ba9 : 0x3a04143;
            put(cold_caller, 0, image + write.executed_store_rva);
            require(prepare(write.executed_store_rva - 5) && receive_both()
                    && trace.store(root_stack, selected, write, world_identity).has_value(),
                    "the other Cold callsite did not bind its executed store");
            write.executed_store_rva = original_rva;
            put(cold_caller, 0, image + original_rva);
        }
        require(prepare(root_call) && receive_both(), "exact native factory return did not reach the store");
        write.creation_id = 0;
        const auto bound = trace.store(root_stack, selected, write, world_identity);
        require(bound && bound->token.attachment == selected && bound->token.token == token.token
                && bound->token.creation_id != 0 && !trace.store(root_stack, selected, write, world_identity),
                "exact store did not bind once to a collector-issued factory invocation");

        const NativeWaterOwnedTokenCopy storage{write.attachment, cold ? 0u : 1u, write.appended_token};
        require(!current_native_water_token(*bound, newer_attachment, world, storage)
                && !current_native_water_token(*bound, selected, newer_world, storage),
                "the guarded observer received stale factory ownership");
        auto wrong_storage = storage;
        if (cold) {
            wrong_storage.attachment.bytes = wrong_storage.attachment.bytes.first(0x1b0);
        } else {
            --wrong_storage.entry_index;
        }
        require(!current_native_water_token(*bound, selected, world, wrong_storage),
                "incomplete or mismatched attachment storage established current ownership");
        const auto current = current_native_water_token(*bound, selected, world, storage);
        require(current.has_value(), "fresh factory token was unavailable to guarded membership");
        return *current;
    }

    void verify_membership(const ObservedWaterToken& token, const NativeWaterTokenWriteCopy& write,
                           const ObservedWaterSource& source, const AuthoredWaterAsset& asset,
                           const DeliveredWaterAsset& delivery) const
    {
        constexpr std::uint64_t world_address = 0x310000;
        constexpr std::uint64_t context_address = 0x320000;
        constexpr std::uint64_t pages_address = 0x330000;
        constexpr std::uint64_t page_address = 0x340000;
        constexpr std::uint32_t handle = 0x1200002c;
        std::array<std::uint8_t, 8> context_slot{};
        std::array<std::uint8_t, 8> fallback_slot{};
        std::array<std::uint8_t, 0x68> context{};
        std::array<std::uint8_t, 0x128> world{};
        std::array<std::uint8_t, 8> page_pointer{};
        std::array<std::uint8_t, 0xb8> body{};
        const auto image = token.attachment.image_base;
        put(context_slot, 0, context_address);
        put(fallback_slot, 0, world_address);
        put(context, 0x60, world_address);
        put(world, 0, image + 0x60df460);
        put(world, 0x18, image + 0x60df198);
        put(world, 0x20, image + 0x60def90);
        put(world, 0x40, pages_address);
        put(world, 0x124, std::uint32_t{64});
        put(page_pointer, 0, page_address);
        put(body, 0x50, handle);
        body[0x54] = 2;
        body[0x8c] = 1;
        constexpr std::uint64_t owner = 0x321000;
        constexpr std::uint64_t world_stack = 0x950000;
        std::array<std::uint8_t, 8> owner_slot{}, owner_header{}, context_link{};
        put(owner_slot, 0, owner);
        put(owner_header, 0, image + 0x60e16a0);
        put(context_link, 0, context_address);
        const NativeWaterWorldOwnerCopy world_owner{
            {image + 0x70ddac8, owner_slot}, {owner, owner_header}, {owner + 0x340, context_link},
            {0, {image + 0x70dc2f0, context_slot}, {context_address, context},
             {image + 0x71ac260, fallback_slot}, {world_address, world}},
        };
        NativeWaterWorldLifetimeTrace worlds(image);
        require(worlds.begin({water_world_initialize, world_stack, owner})
                && worlds.complete({water_world_initialized, world_stack - 0x138, owner}, world_owner),
                "the factory fixture world did not publish a lifetime");
        const auto world_sample = worlds.current(1, world_owner);
        require(world_sample.has_value(), "fresh native world could not supply the factory");
        const auto copied_world = *world_sample;
        const NativeWaterFactoryCopy factory{
            0x3505a80, world_address + 0x18, token.token, token.attachment.address,
            token.attachment.generation, token.creation_id
        };
        const auto bound = std::optional{verify_factory_transport(token, write, copied_world)};
        const NativeWaterMembershipCopy active{
            0x3ccff90, world_address + 0x20, token.token, true,
            NativeWaterHandleResolution{0x3ccffb2, world_address + 0x10e8, token.token, handle, true},
            {pages_address + 8, page_pointer}, {page_address + 0x180, body}
        };
        require(match_native_water_membership(*bound, active, copied_world) == NativeWaterMembership::active,
                "active indirect token refused");

        constexpr std::uint64_t shape_address = 0x350000;
        constexpr std::uint64_t dispatch_table_address = 0x360000;
        constexpr std::uint64_t dispatch_target = 0x370000;
        constexpr std::uint8_t shape_type = 7;
        std::array<std::uint8_t, 0x19> shape{};
        std::array<std::uint8_t, 8> dispatch_table_slot{};
        std::array<std::uint8_t, 8> dispatch_entry{};
        put(body, 0x78, shape_address);
        shape[0x18] = shape_type;
        put(dispatch_table_slot, 0, dispatch_table_address);
        put(dispatch_entry, 0, dispatch_target);
        const NativeWaterShapeMassDispatchCopy dispatch{
            0x3cbcd71, 0x3cbcd8d, 0x3cbcdb1, active.receiver, token.token, active.body.address,
            shape_address, dispatch_target,
            NativeWaterHandleResolution{0x3ccfe92, world_address + 0x10e8, token.token, handle, true},
            {shape_address, shape}, {image + 0x704f550, dispatch_table_slot},
            {dispatch_table_address + shape_type * 0x200 + 0x38, dispatch_entry}
        };
        const auto observed = match_native_water_shape_mass_dispatch(*bound, active, dispatch, copied_world);
        require(observed && observed->handle == handle && observed->body == active.body.address
                && observed->shape == shape_address && observed->shape_type == shape_type
                && observed->target == dispatch_target, "active body mass-property dispatch refused");
        auto wrong_dispatch = dispatch;
        wrong_dispatch.body_resolution->handle += 0x01000000;
        require(!match_native_water_shape_mass_dispatch(*bound, active, wrong_dispatch, copied_world),
                "recycled handle at body lookup admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.body_return_rva++;
        require(!match_native_water_shape_mass_dispatch(*bound, active, wrong_dispatch, copied_world),
                "unrelated body lookup admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.returned_body += 0xc0;
        require(!match_native_water_shape_mass_dispatch(*bound, active, wrong_dispatch, copied_world),
                "other returned body admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.shape.address++;
        wrong_dispatch.shape_argument++;
        require(!match_native_water_shape_mass_dispatch(*bound, active, wrong_dispatch, copied_world),
                "other body shape admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.dispatch_entry.address += 0x200;
        require(!match_native_water_shape_mass_dispatch(*bound, active, wrong_dispatch, copied_world),
                "different shape type's dispatch row admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.dispatch_target++;
        require(!match_native_water_shape_mass_dispatch(*bound, active, wrong_dispatch, copied_world),
                "different native dispatch target admitted");

        const std::array<std::array<double, 3>, 3> basis{{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}};
        const std::array<double, 3> translation{-10175.39453125, 512.2406005859375, -4408.37255859375};
        for (std::size_t axis = 0; axis < basis.size(); ++axis) {
            for (std::size_t component = 0; component < basis[axis].size(); ++component) {
                put(body, axis * 0x10 + component * sizeof(float), static_cast<float>(basis[axis][component]));
            }
            put(body, 0x30 + axis * sizeof(float), static_cast<float>(translation[axis]));
        }
        const auto pose = match_native_water_body_pose(*bound, active, dispatch, copied_world);
        require(pose && pose->basis == basis && pose->translation == translation
                && pose->shape.body == active.body.address && pose->shape.shape == shape_address,
                "rotated and translated active body pose was refused");
        auto wrong_pose = dispatch;
        wrong_pose.body_resolution->handle += 0x01000000;
        require(!match_native_water_body_pose(*bound, active, wrong_pose, copied_world),
                "body pose admitted a recycled handle");
        constexpr std::array<float, 3> residual{0x1p-16f, -0x1p-17f, 0x1p-16f};
        std::array<double, 3> precise_translation{};
        for (std::size_t axis = 0; axis < residual.size(); ++axis) {
            put(body, 0x40 + axis * sizeof(float), residual[axis]);
            precise_translation[axis] = translation[axis] + residual[axis];
        }
        put(body, 0x4c, std::numeric_limits<float>::quiet_NaN());
        const auto precise_pose = match_native_water_body_pose(*bound, active, dispatch, copied_world);
        require(precise_pose && precise_pose->translation == precise_translation
                && precise_pose->translation != translation,
                "native translation residual was lost or the unused lane was interpreted");
        put(body, 0x44, std::numeric_limits<float>::quiet_NaN());
        require(!match_native_water_body_pose(*bound, active, dispatch, copied_world),
                "body pose admitted a nonfinite translation residual");
        for (std::size_t axis = 0; axis < residual.size(); ++axis) {
            put(body, 0x40 + axis * sizeof(float), 0.0f);
        }
        put(body, 0x4c, 0.0f);
        put(body, 0x08, 1.0f);
        require(!match_native_water_body_pose(*bound, active, dispatch, copied_world),
                "body pose admitted a mirrored basis");
        put(body, 0x08, -1.0f);
        put(body, 0x00, 0.125f);
        require(!match_native_water_body_pose(*bound, active, dispatch, copied_world),
                "body pose admitted nonorthogonal axes");
        put(body, 0x00, 0.0f);
        put(body, 0x34, std::numeric_limits<float>::infinity());
        require(!match_native_water_body_pose(*bound, active, dispatch, copied_world),
                "body pose admitted a nonfinite translation");
        put(body, 0x34, static_cast<float>(translation[1]));

        constexpr std::uint64_t query_receiver = 0x3d0000;
        constexpr std::uint64_t raw_hit_address = 0x3e0000;
        constexpr std::uint64_t converted_hit_address = 0x3f0000;
        std::array<std::uint8_t, 0xa0> raw_hit{};
        std::array<std::uint8_t, 0x58> converted_hit{};
        std::array<std::uint8_t, 0x10> origin{};
        constexpr double raw_x = -15999.5;
        constexpr double raw_y = 508.2500001;
        constexpr std::array world_position{-10141.0f, 514.375f, -4437.0f};
        put(raw_hit, 0x10, raw_x);
        put(raw_hit, 0x18, raw_y);
        put(raw_hit, 0x20, 3420.25);
        put(raw_hit, 0x60, token.token);
        put(converted_hit, 8, world_position);
        put(converted_hit, 0x14, -141.0f);
        put(converted_hit, 0x1c, 563.0f);
        put(converted_hit, 0x20, std::int16_t{-10});
        put(converted_hit, 0x22, std::int16_t{-5});
        put(converted_hit, 0x40, token.token);
        put(origin, 0, -141.5f);
        put(origin, 4, 6.125f);
        put(origin, 8, 142.75f);
        put(origin, 0xc, std::int16_t{6});
        put(origin, 0xe, std::int16_t{-8});
        const NativeWaterSurfaceHitCopy surface_hit{
            0x7d80a7, 0x3cfc743, 0x7d80cf, 0x3cfad2a, 0x3513d27, true, 8,
            query_receiver, query_receiver, token.token, converted_hit_address, raw_hit_address,
            converted_hit_address, active.receiver, token.token, active.body.address, shape_address,
            dispatch.body_resolution, {raw_hit_address, raw_hit}, {converted_hit_address, converted_hit},
            {image + 0x71c08f0, origin}
        };
        const auto match_surface = [&](const NativeWaterSurfaceHitCopy& copy) {
            return match_native_water_surface_hit(*bound, active, copy, copied_world);
        };
        const auto surface = match_surface(surface_hit);
        require(surface && surface->body == active.body.address && surface->handle == handle
                && surface->top_shape == shape_address && surface->world_position == world_position
                && surface->world_position[1] != translation[1],
                "classified water hit did not yield its converted position");
        verify_surface_binding(source, asset, delivery, *pose, *surface);
        verify_native_water_correction_hit(*bound, active, copied_world, surface_hit, *surface);
        constexpr std::uint64_t status_address = 0x510000;
        constexpr std::uint64_t player_context_address = 0x520000;
        constexpr std::uint64_t player_address = 0x530000;
        constexpr std::uint64_t session_address = 0x540000;
        constexpr std::uint64_t manager_address = 0x550000;
        constexpr std::uint64_t user_address = 0x560000;
        constexpr std::uint64_t guard_address = 0x570000;
        std::array<std::uint8_t, 0x70> player_status{};
        std::array<std::uint8_t, 0x10> player_context{};
        std::array<std::uint8_t, 0xa8> player{};
        std::array<std::uint8_t, 8> session_slot{};
        std::array<std::uint8_t, 0x38> session{};
        std::array<std::uint8_t, 0x60> actor_manager{};
        std::array<std::uint8_t, 0xd8> selected_user{};
        std::array<std::uint8_t, 0x11> main_guard{};
        put(player_status, 0x68, player_context_address);
        put(player_context, 8, player_address);
        put(player, 0, image + 0x5914848);
        player[0x94] = 1;
        put(player, 0xa0, user_address);
        put(session_slot, 0, session_address);
        put(session, 0x30, manager_address);
        put(actor_manager, 0x58, user_address);
        put(selected_user, 0xd0, player_address);
        put(main_guard, 0, image + 0x5900468);
        put(main_guard, 8, player_address);
        main_guard[0x10] = 1;
        const NativePlayerWaterSurfaceHitCopy player_hit{
            0x7d62f4, status_address, 0x5e21bb, player_address, surface_hit,
            {status_address, player_status}, {player_context_address, player_context},
            {{player_address, player}, {image + 0x71c0100, session_slot}, {session_address, session},
             {manager_address, actor_manager}, {user_address, selected_user}}, {guard_address, main_guard}
        };
        verify_native_selected_actor_reader(image, player_hit.player);
        verify_native_water_support(*bound, active, copied_world, surface_hit, *surface, player_hit.player);
        const auto match_player_surface = [&](const NativePlayerWaterSurfaceHitCopy& copy) {
            return match_native_player_water_surface_hit(*bound, active, copy, copied_world);
        };
        const auto player_surface = match_player_surface(player_hit);
        require(player_surface && player_surface->body == surface->body
                && player_surface->world_position == surface->world_position,
                "the selected player's guarded status hit was refused");

        constexpr std::uint64_t invocation = 19;
        constexpr std::uint64_t query_input = 0x580000;
        constexpr std::uint64_t xyz_output = 0x590000;
        constexpr std::uint64_t flag_output = 0x590080;
        std::array<std::uint8_t, 12> output_xyz{};
        std::array<std::uint8_t, 1> output_flag{1};
        put(output_xyz, 0, world_position);
        const NativePlayerWaterFallbackCopy fallback{
            invocation, player_hit, query_input,
            {invocation, 0x7d816f, query_receiver, query_input, converted_hit_address, 0},
            invocation, 0x7d8192, 1, xyz_output, flag_output,
            {xyz_output, output_xyz}, {flag_output, output_flag}
        };
        const auto match_fallback = [&](const NativePlayerWaterFallbackCopy& copy) {
            return match_native_player_water_fallback(*bound, active, copy, copied_world);
        };
        const auto completed = match_fallback(fallback);
        require(completed && completed->first.body == surface->body
                && completed->first.world_position == world_position
                && completed->position_output == xyz_output && completed->success_output == flag_output,
                "completed selected-player fallback did not preserve the first hit and its outputs");
        const auto reject_fallback = [&](auto alter, const char* failure) {
            auto changed = fallback;
            alter(changed);
            require(!match_fallback(changed), failure);
        };
        reject_fallback([](auto& c) { ++c.clearance.invocation; }, "clearance from another invocation admitted");
        reject_fallback([](auto& c) { ++c.completion_invocation; }, "completion from another invocation admitted");
        reject_fallback([](auto& c) { c.clearance.query_return_rva = c.first.hit.query_return_rva; },
                        "the first query was accepted as the clearance query");
        reject_fallback([](auto& c) { ++c.clearance.receiver; }, "clearance on another receiver admitted");
        reject_fallback([](auto& c) { ++c.clearance.input_packet; }, "clearance on another input packet admitted");
        reject_fallback([](auto& c) { ++c.clearance.output_packet; }, "clearance with another output packet admitted");
        reject_fallback([](auto& c) { c.first_query_input = 0; }, "missing first query input admitted");
        reject_fallback([](auto& c) { c.clearance.returned_al = 1; }, "a clearance hit admitted");
        reject_fallback([](auto& c) { c.after_output_stores_rva = 0x7d818e; },
                        "the fallback was accepted before the last output store");
        reject_fallback([](auto& c) { c.returned_al = 0; }, "a failed fallback return admitted");
        reject_fallback([](auto& c) { ++c.position_argument; }, "position copied from another output admitted");
        reject_fallback([](auto& c) { ++c.success_argument; }, "success copied from another output admitted");
        reject_fallback([](auto& c) { c.position.bytes = c.position.bytes.first(11); }, "a partial XYZ admitted");
        reject_fallback([](auto& c) { c.success_argument = c.success.address = c.position.address + 4; },
                        "overlapping XYZ and success outputs admitted");
        reject_fallback([](auto& c) { c.first.main_player_guard_receiver++; }, "an unowned fallback admitted");

        output_flag[0] = 2;
        require(!match_fallback(fallback), "a nonzero byte other than the exact success flag admitted");
        output_flag[0] = 1;
        output_xyz[0] ^= 1;
        require(!match_fallback(fallback), "a changed bit in the completed XYZ admitted");
        output_xyz[0] ^= 1;
        auto reused_packet = converted_hit;
        put(reused_packet, 0x40, token.token + 1);
        reject_fallback([&](auto& c) { c.first.hit.converted_hit.bytes = reused_packet; },
                        "a reused packet replaced the preserved first hit");
        require(match_fallback(fallback).has_value(), "restored fallback refused");
        auto wrong_owner = player_hit;
        wrong_owner.fallback_receiver++;
        require(!match_player_surface(wrong_owner), "unrelated status invocation admitted");
        wrong_owner = player_hit;
        wrong_owner.fallback_return_rva++;
        require(!match_player_surface(wrong_owner), "a different status caller was admitted");
        wrong_owner = player_hit;
        wrong_owner.main_player_guard_receiver++;
        require(!match_player_surface(wrong_owner), "guard invoked on another actor admitted");
        wrong_owner = player_hit;
        wrong_owner.main_player_guard_return_rva = 0x6f49df;
        require(!match_player_surface(wrong_owner), "guard from another native route admitted");
        wrong_owner = player_hit;
        wrong_owner.hit.query_return_rva = 0x98ccf4;
        wrong_owner.hit.classification = 0x38;
        require(!match_player_surface(wrong_owner), "separate position-correction hit admitted");
        wrong_owner = player_hit;
        wrong_owner.main_player_guard = {};
        require(!match_player_surface(wrong_owner), "missing main-player guard admitted");
        main_guard[0x10] = 0;
        require(!match_player_surface(player_hit), "failed main-player guard admitted");
        main_guard[0x10] = 1;
        put(main_guard, 8, player_address + 8);
        require(!match_player_surface(player_hit), "guard for another actor admitted");
        put(main_guard, 8, player_address);
        put(main_guard, 0, image + 0x5946978);
        require(!match_player_surface(player_hit), "user guard admitted as a main-player actor guard");
        put(main_guard, 0, image + 0x5900468);
        put(selected_user, 0xd0, player_address + 8);
        require(!match_player_surface(player_hit), "a different main-player actor admitted");
        put(selected_user, 0xd0, player_address);
        put(actor_manager, 0x58, user_address + 8);
        require(!match_player_surface(player_hit), "unselected user admitted");
        put(actor_manager, 0x58, user_address);
        put(player_context, 8, player_address + 8);
        require(!match_player_surface(player_hit), "unrelated context actor admitted");
        put(player_context, 8, player_address);
        player[0x94] = 0;
        require(!match_player_surface(player_hit), "inactive player identity admitted");
        player[0x94] = 1;
        put(player, 0, image + 0x5900468);
        require(!match_player_surface(player_hit), "untyped player admitted");
        put(player, 0, image + 0x5914848);
        require(match_player_surface(player_hit).has_value(), "restored player witness refused");

        auto unrelated_hit = surface_hit;
        unrelated_hit.query_return_rva = 0x7d816f;
        require(!match_surface(unrelated_hit), "clearance query admitted as a water surface");
        unrelated_hit = surface_hit;
        unrelated_hit.hit = false;
        require(!match_surface(unrelated_hit), "unsuccessful query admitted as a water surface");
        unrelated_hit = surface_hit;
        unrelated_hit.classification = 7;
        require(!match_surface(unrelated_hit), "unrelated hit category admitted as a water surface");
        unrelated_hit = surface_hit;
        unrelated_hit.classification_receiver++;
        require(!match_surface(unrelated_hit), "classification from another receiver admitted");
        unrelated_hit = surface_hit;
        unrelated_hit.converter_output++;
        require(!match_surface(unrelated_hit), "another conversion admitted");
        unrelated_hit = surface_hit;
        unrelated_hit.body_resolution->handle += 0x01000000;
        require(!match_surface(unrelated_hit), "water surface admitted a recycled body");
        unrelated_hit = surface_hit;
        unrelated_hit.returned_top_shape++;
        require(!match_surface(unrelated_hit), "water surface admitted a different top shape");
        unrelated_hit = surface_hit;
        unrelated_hit.origin.address += 8;
        require(!match_surface(unrelated_hit), "water surface admitted a different origin");
        put(converted_hit, 0x40, token.token + 1);
        require(!match_surface(surface_hit), "water surface admitted a different converted key");
        put(converted_hit, 0x40, token.token);
        put(converted_hit, 0x0c, world_position[1] + 1.0f);
        require(!match_surface(surface_hit), "water surface admitted a different converted height");
        put(converted_hit, 0x0c, world_position[1]);
        put(converted_hit, 0x08, world_position[0] + 1.0f);
        require(!match_surface(surface_hit), "water surface admitted an altered world X");
        put(converted_hit, 0x08, world_position[0]);
        put(converted_hit, 0x1c, -437.0f);
        require(!match_surface(surface_hit), "water surface admitted an altered local Z");
        put(converted_hit, 0x1c, 563.0f);
        put(converted_hit, 0x20, std::int16_t{-9});
        require(!match_surface(surface_hit), "water surface omitted the negative tile carry");
        put(converted_hit, 0x20, std::int16_t{-10});
        put(origin, 0xc, std::int16_t{-32768});
        put(converted_hit, 0x20, std::int16_t{32752});
        put(converted_hit, 0x08, 32751860.0f);
        require(!match_surface(surface_hit), "water surface admitted a wrapped tile index");
        put(origin, 0xc, std::int16_t{6});
        put(converted_hit, 0x20, std::int16_t{-10});
        put(converted_hit, 0x08, world_position[0]);
        put(raw_hit, 0x10, -32769000.0);
        require(!match_surface(surface_hit), "water surface admitted an out-of-range raw X tile");
        put(raw_hit, 0x10, raw_x);
        put(raw_hit, 0x18, std::numeric_limits<double>::max());
        require(!match_surface(surface_hit), "water surface admitted an out-of-range raw height");
        put(raw_hit, 0x18, std::numeric_limits<double>::quiet_NaN());
        require(!match_surface(surface_hit), "water surface admitted a nonfinite raw height");
        put(raw_hit, 0x18, raw_y);
        const auto direct_hit_key = (std::uint64_t{1} << 63) | handle;
        auto direct_hit = surface_hit;
        direct_hit.classified_key = direct_hit_key;
        direct_hit.body_key = direct_hit_key;
        direct_hit.body_resolution.reset();
        put(raw_hit, 0x60, direct_hit_key);
        put(converted_hit, 0x40, direct_hit_key);
        require(match_surface(direct_hit).has_value(), "water surface refused the exact direct body handle");

        constexpr std::uint64_t provider_address = 0x380000;
        constexpr std::uint64_t sample_address = 0x390000;
        constexpr std::uint64_t list_address = 0x3a0000;
        constexpr std::uint64_t records_address = 0x3b0000;
        constexpr std::uint64_t candidate_address = records_address + 0x18;
        std::array<std::uint8_t, 8> provider_type{};
        std::array<std::uint8_t, 8> provider_slot{};
        std::array<std::uint8_t, 0x10> candidates{};
        std::array<std::uint8_t, 0x18> candidate{};
        put(provider_type, 0, image + 0x60e16a0);
        put(provider_slot, 0, provider_address);
        put(candidates, 0, records_address);
        put(candidates, 8, std::uint32_t{2});
        put(candidates, 0xc, std::uint32_t{4});
        put(candidate, 0, token.token);
        put(candidate, 8, static_cast<std::uint32_t>(token.token));
        put(body, 0xb0, token.token);
        constexpr std::uint64_t bounds_owner_address = 0x3d0000;
        constexpr std::uint64_t bounds_context_address = 0x3e0000;
        constexpr std::uint64_t output_address = 0x3f0000;
        constexpr std::uint64_t keys_address = 0x400000;
        std::array<std::uint8_t, 8> bounds_owner_slot{}, key{};
        std::array<std::uint8_t, 0x10> bounds_owner{}, key_output{};
        std::array<std::uint8_t, 0x18> bounds_context{};
        put(bounds_owner_slot, 0, bounds_owner_address);
        put(bounds_owner, 0, image + 0x56c4b40);
        put(bounds_owner, 8, bounds_context_address);
        put(bounds_context, 8, bounds_owner_address);
        put(bounds_context, 0x10, world_address + 0x28);
        put(key_output, 0, keys_address);
        put(key_output, 8, std::uint32_t{2});
        put(key_output, 0xc, std::uint32_t{0x80000003});
        put(key, 0, token.token);
        const NativeNavigationBoundsKeyCopy bounds_key{
            0x45b51ae, 0x46a6e87, handle & 0xffffff, bounds_owner_address, image + 0x46a7200,
            active.body.address, output_address, {world_address + 0xb90, bounds_owner_slot},
            {bounds_owner_address, bounds_owner}, {bounds_context_address, bounds_context},
            {output_address, key_output}, {keys_address + 8, key}
        };
        const auto matches_bounds_key = [&](const NativeNavigationBoundsKeyCopy& copy) {
            return matches_native_navigation_bounds_key(*bound, active, copied_world, copy, token.token);
        };
        require(matches_bounds_key(bounds_key), "matching SIMD body key refused");
        auto wrong_key = bounds_key;
        wrong_key.hit_index++;
        require(!matches_bounds_key(wrong_key), "unrelated broad-phase hit index admitted");
        wrong_key = bounds_key;
        wrong_key.emitted_entry.address -= 8;
        require(!matches_bounds_key(wrong_key), "earlier broad-phase output entry admitted");
        put(key_output, 0xc, std::uint32_t{0x80000001});
        require(!matches_bounds_key(bounds_key), "broad-phase count beyond capacity admitted");
        put(key_output, 0xc, std::uint32_t{0x80000003});
        put(body, 0xb0, token.token + 1);
        require(!matches_bounds_key(bounds_key), "key from another body admitted");
        put(body, 0xb0, token.token);
        put(bounds_context, 0x10, world_address + 0x38);
        require(!matches_bounds_key(bounds_key), "foreign body manager admitted");
        put(bounds_context, 0x10, world_address + 0x28);
        const std::array<std::uint8_t, 11> before{1, 2, 3, 4, 5, 6, 7, 8, 9, 1, 0};
        auto after = before;
        after.back() = 0x21;
        const NativeNavigationGenerationCopy generation{
            0x217e599, 0x2179d8d, 0x3c0000, provider_address, image + 0x3ce2390, sample_address,
            {image + 0x70dbfe0, provider_slot}, {image + 0x70ddac8, provider_slot},
            {provider_address, provider_type}, {sample_address, after}
        };
        const NativeNavigationShapeSampleCopy contributor{
            0x3ce2c91, 0x3ce7910, 0x3513d27, provider_address, active.receiver, token.token,
            active.body.address, candidate_address, sample_address, 1,
            {list_address, candidates}, {candidate_address, candidate}, {shape_address, shape},
            dispatch.body_resolution, before, after
        };
        const auto matches_contributor = [&](const NativeNavigationShapeSampleCopy& copy) {
            return matches_native_navigation_shape_sample(*bound, active, copied_world, generation, copy);
        };
        require(matches_contributor(contributor), "indirect shape sample contributor refused");
        auto other = contributor;
        other.body_resolution->handle ^= 0x01000000;
        require(!matches_contributor(other), "recycled contributor handle admitted");
        other = contributor;
        other.body_receiver += 8;
        require(!matches_contributor(other), "unrelated contributor world admitted");
        other = contributor;
        other.candidate_index = 2;
        require(!matches_contributor(other), "candidate outside live list admitted");
        other = contributor;
        other.sample_argument++;
        require(!matches_contributor(other), "unrelated sample buffer admitted");
        other = contributor;
        other.sample_after = other.sample_before;
        require(!matches_contributor(other), "unchanged contributor sample admitted");
        other = contributor;
        other.sample_after[0]++;
        require(!matches_contributor(other), "unrelated sample mutation admitted");
        shape[0x18] = 9;
        require(!matches_contributor(contributor), "compound child route admitted as top shape");
        shape[0x18] = shape_type;
        const auto direct_key = (std::uint64_t{1} << 63) | handle;
        put(candidate, 0, direct_key);
        put(candidate, 8, handle);
        other = contributor;
        other.body_key = direct_key;
        other.body_resolution.reset();
        require(matches_contributor(other), "direct handle for the same active body refused");
        put(candidate, 8, handle ^ 0x01000000);
        require(!matches_contributor(other), "inconsistent candidate packed handle admitted");
        const auto recycled_handle = handle ^ 0x01000000;
        const auto recycled_key = (std::uint64_t{1} << 63) | recycled_handle;
        put(candidate, 0, recycled_key);
        put(candidate, 8, recycled_handle);
        other.body_key = recycled_key;
        require(!matches_contributor(other), "recycled direct handle admitted");
        put(candidate, 0, direct_key);
        put(candidate, 8, handle);
        other.body_key = direct_key;
        put(candidates, 0xc, std::uint32_t{1});
        require(!matches_contributor(other), "candidate count beyond capacity admitted");

        auto wrong_factory = factory;
        wrong_factory.receiver += 8;
        require(!bind_native_water_factory_world(token, wrong_factory, copied_world), "unrelated factory interface admitted");
        wrong_factory = factory;
        wrong_factory.attachment_generation--;
        require(!bind_native_water_factory_world(token, wrong_factory, copied_world), "stale factory attachment admitted");
        wrong_factory = factory;
        wrong_factory.creation_id++;
        require(!bind_native_water_factory_world(token, wrong_factory, copied_world), "other factory invocation admitted");
        wrong_factory = factory;
        wrong_factory.factory_token++;
        require(!bind_native_water_factory_world(token, wrong_factory, copied_world), "other factory token admitted");
        auto wrong_world = copied_world;
        wrong_world.generation++;
        require(!match_native_water_membership(*bound, active, wrong_world), "reused world address admitted");
        put(context, 0x60, world_address + 8);
        require(!match_native_water_membership(*bound, active, copied_world), "wrong default world admitted");
        put(context, 0x60, world_address);

        auto exists = active;
        exists.predicate_entry_rva = 0x3ccfef0;
        exists.resolution->resolver_return_rva = 0x3ccff12;
        exists.body.bytes = exists.body.bytes.first(0x55);
        require(match_native_water_membership(*bound, exists, copied_world) == NativeWaterMembership::present,
                "presence incorrectly required or inferred an active bit");
        auto inactive = active;
        inactive.predicate_result = false;
        body[0x8c] = 0;
        require(match_native_water_membership(*bound, inactive, copied_world) == NativeWaterMembership::present,
                "allocated inactive token was refused");
        require(!match_native_water_membership(*bound, active, copied_world), "inconsistent predicate result admitted");
        require(!match_native_water_shape_mass_dispatch(*bound, inactive, dispatch, copied_world),
                "inactive body mass-property dispatch admitted");
        auto wrong = inactive;
        wrong.resolution->receiver += 8;
        require(!match_native_water_membership(*bound, wrong, copied_world), "unrelated resolver admitted");
        wrong = inactive;
        wrong.page_pointer.address -= 8;
        require(!match_native_water_membership(*bound, wrong, copied_world), "wrong page admitted");
        wrong = inactive;
        wrong.body.address += 0xc0;
        require(!match_native_water_membership(*bound, wrong, copied_world), "wrong body row admitted");
        put(body, 0x50, handle + 0x01000000);
        require(match_native_water_membership(*bound, inactive, copied_world) == NativeWaterMembership::absent,
                "recycled body index remained a member");
        wrong = inactive;
        wrong.resolution->resolved = false;
        wrong.page_pointer = wrong.body = {};
        require(match_native_water_membership(*bound, wrong, copied_world) == NativeWaterMembership::absent,
                "qualified failed handle resolution was refused");

        auto direct = token;
        direct.token = (std::uint64_t{1} << 63) | handle;
        auto direct_factory = factory;
        direct_factory.factory_token = direct.token;
        const auto direct_bound = bind_native_water_factory_world(direct, direct_factory, copied_world);
        require(direct_bound.has_value(), "direct token world binding refused");
        auto direct_copy = active;
        direct_copy.resolution.reset();
        direct_copy.token_argument = direct.token;
        put(body, 0x50, handle);
        body[0x8c] = 1;
        require(match_native_water_membership(*direct_bound, direct_copy, copied_world) == NativeWaterMembership::active,
                "direct token did not match active row");
        verify_queued_removal(*bound, copied_world);
        verify_queued_removal(*direct_bound, copied_world);
        verify_copied_membership(*bound, *direct_bound, copied_world, active, body, handle);
        NativeWaterActiveBodyTrace native_active;
        constexpr std::uint64_t predicate_stack = 0x8ff000;
        const NativeWaterActivePredicateEntry predicate_entry{
            0x3ccff9c, predicate_stack, active.receiver, token.token
        };
        const NativeWaterActivePredicateResult predicate_result{
            0x3cd0020, predicate_stack, active.receiver, page_address, 2 * 0xc0, 1, handle
        };
        require(native_active.begin(predicate_entry, *bound), "indirect active predicate refused");
        const auto observed_active = native_active.finish(predicate_result, *bound);
        require(observed_active && observed_active->token == *bound && observed_active->body == active.body.address
                    && observed_active->handle == handle,
                "active predicate registers did not match the expected indirect body");
        require(!native_active.finish(predicate_result, *bound), "active predicate result was reused");

        auto direct_entry = predicate_entry;
        direct_entry.token_argument = direct.token;
        require(native_active.begin(direct_entry, *direct_bound), "direct active predicate refused");
        const auto observed_direct = native_active.finish(predicate_result, *direct_bound);
        require(observed_direct && observed_direct->token == *direct_bound
                    && observed_direct->body == direct_copy.body.address && observed_direct->handle == handle,
                "active predicate registers did not match the expected direct body");

        const auto reject_result = [&](auto change, const char* failure) {
            require(native_active.begin(direct_entry, *direct_bound), "direct active predicate setup refused");
            auto bad = predicate_result;
            change(bad);
            require(!native_active.finish(bad, *direct_bound)
                        && !native_active.finish(predicate_result, *direct_bound), failure);
        };
        reject_result([](auto& r) { r.rva = 0x3cd0028; }, "inactive native branch reported active");
        reject_result([](auto& r) { r.stack -= 0x40; }, "other native invocation reported active");
        reject_result([](auto& r) { r.receiver += 0x20; }, "other receiver reported active");
        reject_result([](auto& r) { r.handle ^= 0x01000000; }, "recycled direct handle reported active");
        reject_result([](auto& r) { ++r.page_index; }, "wrong native page index reported active");
        reject_result([](auto& r) { r.row_offset += 0xc0; }, "wrong native row offset reported active");
        reject_result([](auto& r) { r.page = UINT64_MAX - 0xc0; }, "overflowing native page reported active");

        auto foreign = predicate_entry;
        foreign.token_argument++;
        require(!native_active.begin(foreign, *bound), "another token entered the active predicate trace");
        auto newer = *bound;
        ++newer.token.attachment.generation;
        require(native_active.begin(predicate_entry, *bound) && !native_active.finish(predicate_result, newer),
                "retired and recreated attachment inherited an in-flight result");
        require(native_active.begin(predicate_entry, *bound)
                    && !native_active.finish(predicate_result, std::nullopt),
                "withdrawn token inherited an in-flight result");
        require(native_active.begin(predicate_entry, *bound) && !native_active.begin(predicate_entry, *bound)
                    && !native_active.finish(predicate_result, *bound),
                "reentrant predicate kept its earlier invocation");
        require(native_active.begin(predicate_entry, *bound), "active trace did not recover after reentry");
        native_active.report_loss();
        require(!native_active.finish(predicate_result, *bound), "lost native predicate result reported active");

        auto shape_entry = predicate_entry;
        shape_entry.rva = active_shape_predicate_entry;
        auto shape_row = predicate_result;
        shape_row.rva = active_shape_predicate_row;
        const NativeWaterActiveShapeReturn shape_positive{
            active_shape_return_positive, predicate_stack + 0x30, active.receiver, 1
        };
        struct ShapeCaller {
            std::uint64_t at;
            std::uint64_t return_address;
        } shape_caller{predicate_stack + 0x28, image + 0x3cbcd71};
        const auto read_caller = [](void* context, std::uint64_t at,
                                    std::span<std::uint8_t> out) noexcept -> std::size_t {
            const auto& caller = *static_cast<ShapeCaller*>(context);
            if (at != caller.at || out.size() != sizeof(caller.return_address)) {
                return 0;
            }
            std::memcpy(out.data(), &caller.return_address, out.size());
            return out.size();
        };
        const auto begin_shape = [&] { return native_active.begin_shape(shape_entry, *bound, read_caller, &shape_caller); };
        require(begin_shape() && native_active.capture_shape_row(shape_row), "typed shape predicate refused its row");
        const auto shape_active = native_active.finish_shape(shape_positive, *bound);
        require(shape_active && shape_active->body == active.body.address && shape_active->handle == handle
                    && shape_active->token == *bound && !native_active.finish_shape(shape_positive, *bound),
                "the native positive continuation did not confirm exactly one active row");
        auto shape_negative = shape_positive;
        shape_negative.rva = active_shape_return_negative;
        shape_negative.al = 0;
        require(begin_shape() && native_active.capture_shape_row(shape_row)
                    && !native_active.finish_shape(shape_negative, *bound)
                    && !native_active.finish_shape(shape_positive, *bound), "negative shape result left a stale active row");
        require(begin_shape() && !native_active.finish_shape(shape_positive, *bound),
                "positive continuation without a row proved membership");
        require(begin_shape() && native_active.capture_shape_row(shape_row)
                    && !native_active.finish_shape(shape_positive, newer), "a recycled token inherited the active shape row");
        require(begin_shape() && native_active.capture_shape_row(shape_row), "could not stage an active row before retirement");
        const auto retired_check = native_active.finish_shape_check(shape_positive, newer);
        require(retired_check && retired_check->receiver == shape_entry.receiver
                    && retired_check->key == shape_entry.token_argument && !retired_check->row,
                "a completed check after retirement did not revoke the earlier row");
        ++shape_caller.return_address;
        require(!begin_shape() && !native_active.capture_shape_row(shape_row),
                "a different caller entered the shape predicate");

        NativeWaterBodyDeactivationTrace deactivation;
        constexpr std::uint64_t removal_stack = 0x93c000;
        constexpr std::uint64_t batch_entry = 0x930008;
        const NativeWaterBodyDeactivationEntry removal{
            0x453e873, removal_stack, world_address + 0x18, batch_entry, handle
        };
        const NativeWaterBodyDeactivationStore clear_active{
            0x453e8d5, removal_stack, removal.receiver, batch_entry, active.body.address, 2
        };
        require(deactivation.begin(removal), "native deactivation did not admit the packed handle");
        const auto clearing = deactivation.before_store(clear_active);
        require(clearing && clearing->invalidates(*observed_active) && clearing->invalidates(*observed_direct),
                "the native active-bit clear did not invalidate the matching body observations");
        require(!deactivation.before_store(clear_active), "the same deactivation result was reused");

        auto another_observation = *observed_active;
        another_observation.handle ^= 0x01000000;
        require(!clearing->invalidates(another_observation), "old deactivation invalidated a recycled handle");
        another_observation = *observed_active;
        another_observation.body += 0xc0;
        require(!clearing->invalidates(another_observation), "old deactivation invalidated a different row");
        another_observation = *observed_active;
        another_observation.token.world += 0x100;
        require(!clearing->invalidates(another_observation), "old deactivation invalidated a different world");

        const auto reject_clear = [&](auto change, const char* failure) {
            require(deactivation.begin(removal), "native deactivation setup refused");
            auto bad = clear_active;
            change(bad);
            require(!deactivation.before_store(bad) && !deactivation.before_store(clear_active), failure);
        };
        reject_clear([](auto& s) { s.rva = 0x453e8dc; }, "after-store event paired with a pre-store observation");
        reject_clear([](auto& s) { s.stack -= 0x20; }, "nested removal stack reused the earlier batch entry");
        reject_clear([](auto& s) { s.receiver += 0x20; }, "another removal receiver reused the earlier handle");
        reject_clear([](auto& s) { s.batch_entry += 4; }, "another batch entry reused the earlier handle");
        reject_clear([](auto& s) { ++s.row_index; }, "wrong row index accepted for the batch handle");
        reject_clear([](auto& s) { s.body = UINT64_MAX - 0x20; }, "overflowing removal body was accepted");
        require(deactivation.begin(removal) && !deactivation.begin(removal)
                    && !deactivation.before_store(clear_active),
                "overlapping removal entries did not invalidate the trace");
        require(deactivation.begin(removal), "removal trace did not recover after overlap");
        deactivation.report_loss();
        require(!deactivation.before_store(clear_active), "a lost event was published as deactivation");

        auto direct_dispatch = dispatch;
        direct_dispatch.body_token_argument = direct.token;
        require(!match_native_water_shape_mass_dispatch(*direct_bound, direct_copy, direct_dispatch, copied_world),
                "direct body lookup with indirect resolution admitted");
        direct_dispatch.body_resolution.reset();
        require(match_native_water_shape_mass_dispatch(*direct_bound, direct_copy, direct_dispatch, copied_world)
                    .has_value(),
                "direct active body mass-property dispatch refused");
    }

    void verify_surface_binding(const ObservedWaterSource& source, const AuthoredWaterAsset& asset,
                                const DeliveredWaterAsset& delivery, const ObservedWaterBodyPose& pose,
                                const ObservedWaterSurfaceHit& hit) const
    {
        constexpr WaterFootprintPoint mark{-10141, -4437};
        const auto qualify = [&](const ObservedWaterSource& placement, const DeliveredWaterAsset& package,
                                 const ObservedWaterBodyPose& body_pose, const ObservedWaterSurfaceHit& sample) {
            return qualify_native_water_surface(placement, retained, package, asset, body_pose, sample, mark);
        };
        const auto result = qualify(source, delivery, pose, hit);
        const AuthoredWaterIdentity expected{asset.root, asset.pami_path, source.scene_uuid};
        require(result && result->placement == expected && result->pose.translation == pose.translation
                && result->fluid_hit_position == hit.world_position
                && result->fluid_hit_position[1] != result->pose.translation[1],
                "same-placement body and fluid hit were not joined");
        const auto wrong_mark = WaterFootprintPoint{mark.world_x, mark.world_z + 1};
        require(!qualify_native_water_surface(source, retained, delivery, asset, pose, hit, wrong_mark),
                "surface from another point on the same body was joined");
        const auto invalid_mark = WaterFootprintPoint{std::numeric_limits<double>::max(), mark.world_z};
        require(!qualify_native_water_surface(source, retained, delivery, asset, pose, hit, invalid_mark),
                "out-of-range mark was joined");

        auto other_scene = source;
        other_scene.scene_address++;
        other_scene.scene_uuid[0]++;
        require(!qualify(other_scene, delivery, pose, hit), "another Scene sharing the PAMI was joined");
        other_scene = source;
        other_scene.scene_generation++;
        require(!qualify(other_scene, delivery, pose, hit), "reused Scene address was joined");
        other_scene = source;
        other_scene.mesh_address++;
        require(!qualify(other_scene, delivery, pose, hit), "another Mesh in the Scene was joined");
        auto other_delivery = delivery;
        other_delivery.decoded_sha256[0] ^= 1;
        require(!qualify(source, other_delivery, pose, hit), "unverified package was joined");

        auto other_hit = hit;
        other_hit.token.world_generation++;
        require(!qualify(source, delivery, pose, other_hit), "reused world address was joined");
        other_hit = hit;
        other_hit.token.token.creation_id++;
        require(!qualify(source, delivery, pose, other_hit), "recreated token was joined");
        other_hit = hit;
        other_hit.token.token.attachment.source.resource.generation++;
        require(!qualify(source, delivery, pose, other_hit), "recycled PAMI was joined");
        other_hit = hit;
        other_hit.handle += 0x01000000;
        require(!qualify(source, delivery, pose, other_hit), "recycled body handle was joined");
        other_hit = hit;
        other_hit.top_shape++;
        require(!qualify(source, delivery, pose, other_hit), "another top shape was joined");
    }

    static void verify_retirement(const ObservedWaterToken& cold, const ObservedWaterToken& summer,
                                  CopiedNativeBytes cold_bytes, CopiedNativeBytes summer_bytes)
    {
        constexpr std::uint64_t owner = 0x230000;
        constexpr std::uint64_t queue = 0x240000;
        constexpr std::uint64_t list_address = 0x250000;
        std::array<std::uint8_t, 8> owner_slot{};
        std::array<std::uint8_t, 8> owner_type{};
        std::array<std::uint8_t, 8> queue_link{};
        std::array<std::uint8_t, 8> argument{};
        const auto image_base = cold.attachment.image_base;
        put(owner_slot, 0, owner);
        put(owner_type, 0, image_base + 0x60e16a0);
        put(queue_link, 0, queue);
        put(argument, 0, cold.token);
        const NativePhysicsQueueCopy receiver{
            4, queue, {image_base + 0x70ddac8, owner_slot}, {owner, owner_type}, {owner + 0x10750, queue_link}
        };
        const NativeWaterRetirementRequestCopy cleanup{
            0x10912944, cold.attachment.generation, list_address, 1, 0, 1, cold_bytes, {list_address, argument}
        };
        const auto pending = match_native_water_retirement_request(cold, cleanup, receiver);
        require(pending.has_value(), "Cold retirement request was refused");
        constexpr std::uint64_t batch = 0x260000;
        std::array<std::uint8_t, 8> body_entry{};
        put(body_entry, 0, cold.token);
        const NativeWaterDrainDispatchCopy dispatch{
            0x3cec4d3, 0x3cd9ccf, image_base + 0x6e90190, image_base + 0x34f25b0,
            batch, 3, 2, 1, {batch + 16, body_entry}
        };
        require(matches_native_water_drain_dispatch(*pending, dispatch, receiver), "normal body batch was refused");
        auto lane_zero = dispatch;
        auto lane_zero_request = *pending;
        lane_zero.lane = lane_zero_request.lane = 0;
        lane_zero.dispatch_call_rva = 0x3cd9cb6;
        require(matches_native_water_drain_dispatch(lane_zero_request, lane_zero, receiver), "lane zero was refused");

        auto wrong_request = cleanup;
        wrong_request.cleanup_call_rva = 0x10912959;
        require(!match_native_water_retirement_request(cold, wrong_request, receiver), "direct fallback admitted");
        wrong_request = cleanup;
        wrong_request.token_count = 2;
        require(!match_native_water_retirement_request(cold, wrong_request, receiver), "Cold list shape admitted");
        wrong_request = cleanup;
        wrong_request.attachment_generation--;
        require(!match_native_water_retirement_request(cold, wrong_request, receiver), "stale token lifetime admitted");
        auto wrong_queue = receiver;
        wrong_queue.published_owner_slot.address += 8;
        require(!match_native_water_retirement_request(cold, cleanup, wrong_queue), "other owner global admitted");
        wrong_queue = receiver;
        wrong_queue.owner_queue_link.address += 8;
        require(!matches_native_water_drain_dispatch(*pending, dispatch, wrong_queue), "other queue member admitted");
        wrong_queue = receiver;
        wrong_queue.generation++;
        require(!matches_native_water_drain_dispatch(*pending, dispatch, wrong_queue), "recycled queue admitted");
        auto wrong_dispatch = dispatch;
        wrong_dispatch.drain_caller_return_rva = 0x3ce9782;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "shutdown drain admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.dispatch_call_rva = 0x3cd9c30;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "state lookup admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.lane = 0;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "wrong lane admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.dispatch_call_rva = 0x3cd9d7e;
        wrong_dispatch.target = image_base + 0x34ff5b0;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "constraint removal admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.receiver = owner;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "physics provider admitted as proxy");
        wrong_dispatch = dispatch;
        wrong_dispatch.target++;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "other proxy target admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.token_count = 2;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "entry outside batch admitted");
        wrong_dispatch = dispatch;
        wrong_dispatch.token_entry.address -= 8;
        require(!matches_native_water_drain_dispatch(*pending, wrong_dispatch, receiver), "other batch slot admitted");
        put(body_entry, 0, cold.token + 1);
        require(!matches_native_water_drain_dispatch(*pending, dispatch, receiver), "other token admitted");
        put(body_entry, 0, cold.token);

        put(argument, 0, summer.token);
        const NativeWaterRetirementRequestCopy summer_cleanup{
            0x109992b9, summer.attachment.generation, list_address, 3, 2, 1, summer_bytes, {list_address + 16, argument}
        };
        const auto summer_pending = match_native_water_retirement_request(summer, summer_cleanup, receiver);
        require(summer_pending.has_value(), "Summer request with multiple tokens was refused");
        wrong_request = summer_cleanup;
        wrong_request.token_argument.address -= 8;
        require(!match_native_water_retirement_request(summer, wrong_request, receiver), "wrong array entry admitted");
        wrong_request = summer_cleanup;
        wrong_request.lane = 0;
        require(!match_native_water_retirement_request(summer, wrong_request, receiver), "wrong cleanup lane admitted");
        put(owner_type, 0, image_base + 0x60e21d8);
        require(!matches_native_water_drain_dispatch(*pending, dispatch, receiver), "unconstructed owner type admitted");
    }

    void verify_stream_removal()
    {
        std::array<std::uint8_t, 0xf58> core{};
        std::array<std::uint8_t, 0x60> context{};
        std::array<std::uint8_t, 0x10> link{};
        std::array<std::uint8_t, 0x16> header{};
        const NativeWaterRemovalCopy removal{
            0x3e34f50, 0x3defd8b, 0x3df750c, copy.scene_generation, 0x240000, copy.scene.address,
            {0x210000, core}, {0x220000, context}, copy.scene, {0x230000, link}, {0x240028, header}
        };
        put(core, 0, copy.image_base + 0x60ed268);
        put(core, 0xf50, removal.context.address);
        put(context, 0x38, removal.core.address);
        put(context, 0x58, removal.owner_header.address);
        put(scene, 0x78, removal.owner_link.address);
        put(link, 8, removal.owner_header.address);
        const auto source = decode_native_water_source(copy);
        require(source && matches_streamed_water_scene_removal(*source, removal),
                "exact streamed Scene removal was refused");
        auto other = removal;
        other.removal_return_rva = 0x3e44dda;
        require(!matches_streamed_water_scene_removal(*source, other), "other cleanup caller admitted");
        other = removal;
        other.outer_return_rva = 0;
        require(!matches_streamed_water_scene_removal(*source, other), "unqualified outer caller admitted");
        other = removal;
        other.scene_generation--;
        require(!matches_streamed_water_scene_removal(*source, other), "stale Scene lifetime admitted");
        other = removal;
        other.scene_argument++;
        require(!matches_streamed_water_scene_removal(*source, other), "unrelated Scene argument admitted");
        other = removal;
        other.owner_argument++;
        require(!matches_streamed_water_scene_removal(*source, other), "unrelated owner argument admitted");
        put(context, 0x58, removal.owner_header.address + 8);
        require(!matches_streamed_water_scene_removal(*source, removal), "mismatched owner link admitted");
        put(context, 0x58, removal.owner_header.address);
        header[0x15] = 1;
        require(!matches_streamed_water_scene_removal(*source, removal), "retired owner admitted");
        header[0x15] = 0;
        scene[0x200] ^= 1;
        require(!matches_streamed_water_scene_removal(*source, removal), "reused Scene with another UUID admitted");
        scene[0x200] ^= 1;
    }

    void verify_refusals()
    {
        auto wrong = copy;
        wrong.initialization_return_rva = 0x3defd8b;
        require(!decode_native_water_source(wrong), "removal consumer masqueraded as initialization");
        wrong = copy;
        wrong.scene.bytes = wrong.scene.bytes.first(0x21b);
        require(!decode_native_water_source(wrong), "accepted a truncated Scene");
        wrong = copy;
        wrong.component_list.address++;
        require(!decode_native_water_source(wrong), "accepted unrelated component storage");
        wrong = copy;
        wrong.mesh_scene_link.address++;
        require(!decode_native_water_source(wrong), "accepted unrelated Mesh owner storage");
        wrong = copy;
        wrong.path_text.bytes = wrong.path_text.bytes.first(30);
        require(!decode_native_water_source(wrong), "accepted an unterminated PAMI path");
        put(weak, 8, copy.scene.address + 0x30);
        require(!decode_native_water_source(copy), "accepted a Mesh with the wrong Scene backlink");
        put(weak, 8, copy.scene.address + 0x28);
        put(list, 0, copy.mesh.address);
        require(!decode_native_water_source(copy), "accepted duplicate Mesh membership");
        put(list, 0, std::uint64_t{0x170000});
        put(mesh, 0x138, copy.image_base + 0x6015158);
        require(!decode_native_water_source(copy), "accepted an unrelated resource reference type");
        put(mesh, 0x138, copy.image_base + 0x6015150);
        const auto initial = path[0];
        path[0] = '/';
        require(!decode_native_water_source(copy), "accepted a noncanonical archive path");
        path[0] = initial;
    }
};

PamiDigest digest(std::string_view hex)
{
    require(hex.size() == 64, "invalid fixture digest");
    const auto nibble = [](char ch) { return ch <= '9' ? ch - '0' : ch - 'a' + 10; };
    PamiDigest bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::uint8_t>(nibble(hex[i * 2]) * 16 + nibble(hex[i * 2 + 1]));
    }
    return bytes;
}

std::array<std::uint8_t, 20> pack_descriptor(const AuthoredWaterAsset& asset)
{
    std::array<std::uint8_t, 20> bytes{};
    put(bytes, 0, asset.byte_offset);
    put(bytes, 4, asset.packed_bytes);
    put(bytes, 8, asset.decoded_bytes);
    bytes[12] = asset.packing;
    return bytes;
}

AuthoredWaterIdentity verify_pami_delivery(const AuthoredWaterIdentity& nas, WaterSourceFixture& fixture)
{
    const auto source = decode_native_water_source(fixture.copy);
    require(source.has_value(), "missing copied source identity");
    const auto& parent = fixture.retained;
    const AuthoredWaterAsset river{nas.root, nas.pami_path,
        "H:/SteamLibrary/steamapps/common/Crimson Desert/0015/2.paz", 525020224, 951, 951, 48,
        digest("39bad53e5d89c1787637ae474d908392d2d3dcec538dbe0154ec2d56e9e124f3")};
    auto river_descriptor = pack_descriptor(river);
    const DeliveredWaterAsset delivery{source->resource, nas.pami_path,
        R"(h:\SteamLibrary\steamapps\common\crimson desert\0015\2.PAZ)",
        river_descriptor, river.decoded_bytes, river.decoded_sha256};
    const auto joined = qualify_native_water_origin(*source, parent, delivery, river);
    require(joined == nas,
            "qualified payload did not match the authored water identity");
    fixture.verify_attachment_selection(river, delivery);

    auto mismatched_parent = parent;
    mismatched_parent.resource.generation--;
    require(!qualify_native_water_origin(*source, mismatched_parent, delivery, river),
            "accepted a parent copied from the prior lifetime");
    mismatched_parent = parent;
    mismatched_parent.parent.bytes = mismatched_parent.parent.bytes.first(0x1df);
    require(!qualify_native_water_origin(*source, mismatched_parent, delivery, river),
            "accepted a truncated parent without its retained request path");
    mismatched_parent = parent;
    mismatched_parent.path_string = fixture.copy.path_string;
    require(!qualify_native_water_origin(*source, mismatched_parent, delivery, river),
            "accepted the scene's path buffer as the parent's unrelated string storage");
    mismatched_parent = parent;
    mismatched_parent.path_text = fixture.copy.path_text;
    require(!qualify_native_water_origin(*source, mismatched_parent, delivery, river),
            "accepted the scene's path bytes at a different address");
    mismatched_parent = parent;
    mismatched_parent.path_text.bytes = mismatched_parent.path_text.bytes.first(nas.pami_path.size());
    require(!qualify_native_water_origin(*source, mismatched_parent, delivery, river),
            "accepted an unterminated parent path");
    fixture.parent_path[20] = 'z';
    require(!qualify_native_water_origin(*source, parent, delivery, river),
            "accepted a typed parent retained for a different path");
    fixture.parent_path = fixture.path;
    put(fixture.parent, 0x28, fixture.copy.image_base + 0x6096510);
    require(!qualify_native_water_origin(*source, parent, delivery, river),
            "accepted the adjacent interface vtable as the retained resource header");
    put(fixture.parent, 0x28, fixture.copy.image_base + 0x6096508);

    auto changed = delivery;
    changed.opened_paz_path = {};
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted matching bytes without an observed physical package");
    changed = delivery;
    changed.opened_paz_path = "H:/somewhere-else/0015/2.paz";
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted the same pack ordinal in a different installation");
    changed = delivery;
    changed.opened_paz_path = river.pami_path;
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted a loose replacement as a native package read");
    changed = delivery;
    changed.package_descriptor = changed.package_descriptor.first(19);
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted a truncated package descriptor");
    changed = delivery;
    changed.decoded_bytes--;
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted an incomplete decoded payload");
    put(river_descriptor, 0, river.byte_offset + 1);
    require(!qualify_native_water_origin(*source, parent, delivery, river),
            "accepted a different offset in the same package");
    river_descriptor = pack_descriptor(river);
    river_descriptor[12] = 0;
    require(!qualify_native_water_origin(*source, parent, delivery, river),
            "accepted a descriptor with a different packing method");
    river_descriptor = pack_descriptor(river);
    changed = delivery;
    changed.resource.generation--;
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted a prior lifetime of the same resource address");
    changed = delivery;
    changed.resource.header++;
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted a different resource's delivery");
    changed = delivery;
    changed.pami_path = "leveldata/hda/hda_77b21e715f6d007020.pami";
    require(!qualify_native_water_origin(*source, parent, changed, river),
            "accepted a delivery for a different path");
    fixture.parent[0x58] = 4;
    require(!qualify_native_water_origin(*source, parent, delivery, river),
            "accepted delivery before native resource readiness");
    fixture.parent[0x58] = 5;
    fixture.parent[0x3d] = 1;
    require(!qualify_native_water_origin(*source, parent, delivery, river),
            "accepted delivery for a retired resource");
    fixture.parent[0x3d] = 0;
    put(fixture.mesh, 0x168, std::uint64_t{0});
    const auto pending = decode_native_water_source(fixture.copy);
    require(pending && !qualify_native_water_origin(*pending, parent, delivery, river),
            "early Scene observation should exist without claiming provenance");
    put(fixture.mesh, 0x168, fixture.retained.resource.header);

    auto sea = nas;
    sea.pami_path = "leveldata/hda/hda_77b21e715f6d007020.pami";
    WaterSourceFixture sea_fixture(sea);
    const auto sea_source = decode_native_water_source(sea_fixture.copy);
    require(sea_source.has_value(), "missing copied sea source");
    const auto& sea_parent = sea_fixture.retained;
    const AuthoredWaterAsset base_asset{WaterArchiveRoot::base, sea.pami_path,
        "H:/SteamLibrary/steamapps/common/Crimson Desert/0015/3.paz", 380223264, 417, 417, 48,
        digest("8f9be8ad2db44f28069cadc86363a3d2bf5c6727222a6391a335773365db6a3e")};
    const AuthoredWaterAsset dlc_asset{WaterArchiveRoot::dlc_01, sea.pami_path,
        "H:/SteamLibrary/steamapps/common/Crimson Desert/dlc/dlc_01/0015/1.paz", 206547648, 363, 363, 48,
        digest("afa079afb22b0100e3a4023011a552b638a65d1ba66c300f6bef7eadbc1169bc")};
    const auto dlc_descriptor = pack_descriptor(dlc_asset);
    const DeliveredWaterAsset dlc_delivery{sea_source->resource, sea.pami_path,
        dlc_asset.absolute_paz_path, dlc_descriptor, dlc_asset.decoded_bytes, dlc_asset.decoded_sha256};
    require(!qualify_native_water_origin(*sea_source, sea_parent, dlc_delivery, base_asset),
            "shared path admitted the wrong native archive");
    sea.root = WaterArchiveRoot::dlc_01;
    require(qualify_native_water_origin(*sea_source, sea_parent, dlc_delivery, dlc_asset) == sea,
            "matching DLC bytes were refused");
    changed = dlc_delivery;
    changed.decoded_sha256 = base_asset.decoded_sha256;
    require(!qualify_native_water_origin(*sea_source, sea_parent, changed, dlc_asset),
            "accepted a DLC delivery containing the base version of the same path");
    return *joined;
}

PreparedWaterParts prepared_parts(const WaterChangeRequest& request)
{
    return {request, request, request, request, request, request};
}

void verify_thaw_partition(const ThawOpeningBoundary& boundary, const WaterFootprint& footprint)
{
    const auto mesh = boundary.partition(footprint);
    require(mesh.has_value(), "qualified shoreline could not be partitioned");
    const auto circle = boundary.circle();
    const auto local = [&](const WaterFootprintPoint& point) {
        return ThawBoundaryOffset{point.world_x - circle.world_x, point.world_z - circle.world_z};
    };
    const auto twice_area = [](auto a, auto b, auto c) {
        return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
    };
    using Edge = std::pair<std::size_t, std::size_t>;
    const auto outline = [&](const auto& triangles, double& area) {
        std::set<Edge> edges;
        for (const auto& tri : triangles) {
            const auto t = twice_area(mesh->vertices.at(tri[0]), mesh->vertices.at(tri[1]), mesh->vertices.at(tri[2]));
            require(std::isfinite(t) && t > 0.0, "mesh contains a reversed or degenerate triangle");
            area += t / 2;
            for (std::size_t k = 0; k < tri.size(); ++k) {
                const auto a = tri[k];
                const auto b = tri[(k + 1) % tri.size()];
                if (edges.erase({b, a}) == 0) {
                    require(edges.emplace(a, b).second, "mesh contains a duplicate directed edge");
                }
            }
        }
        return edges;
    };

    double open_area = 0.0;
    double ice_area = 0.0;
    const auto open_edges = outline(mesh->open_water, open_area);
    auto ice_edges = outline(mesh->walkable_ice, ice_area);
    const auto ring = boundary.offsets();
    require(open_edges.size() == ring.size(), "open mesh has an unexpected boundary");
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto next = (i + 1) % ring.size();
        require(mesh->vertices.at(i).x == ring[i].x && mesh->vertices.at(i).z == ring[i].z
                    && open_edges.contains({i, next}) && ice_edges.erase({next, i}) == 1,
                "open water and ice did not share the exact contour");
    }

    const auto shore = footprint.boundary;
    double shore_area = 0.0;
    double perimeter = 0.0;
    for (std::size_t i = 0; i < shore.size(); ++i) {
        const auto a = local(shore[i]);
        const auto b = local(shore[(i + 1) % shore.size()]);
        shore_area += twice_area(ThawBoundaryOffset{0, 0}, a, b) / 2;
        perimeter += std::hypot(b.x - a.x, b.z - a.z);
        require(std::ranges::any_of(ice_edges, [&](const Edge& edge) {
                    const auto point = mesh->vertices.at(edge.first);
                    return point.x == a.x && point.z == a.z;
                }), "partition discarded an original shoreline corner");
    }

    double outer_length = 0.0;
    for (const auto& [start, end] : ice_edges) {
        const auto a = mesh->vertices.at(start);
        const auto b = mesh->vertices.at(end);
        outer_length += std::hypot(b.x - a.x, b.z - a.z);
        const auto on_segment = [&](auto p, auto q, auto test) {
            constexpr double tolerance = 1e-9;
            return std::abs(twice_area(p, q, test)) < tolerance
                && (test.x - p.x) * (test.x - q.x) + (test.z - p.z) * (test.z - q.z) <= tolerance;
        };
        bool follows_shore = false;
        for (std::size_t i = 0; i < shore.size(); ++i) {
            const auto p = local(shore[i]);
            const auto q = local(shore[(i + 1) % shore.size()]);
            follows_shore = follows_shore || (on_segment(p, q, a) && on_segment(p, q, b));
        }
        require(follows_shore, "exterior edge left the original shoreline");
    }
    require(std::abs(outer_length - perimeter) < 1e-9, "partition changed the shoreline perimeter");
    require(std::abs(open_area + ice_area - std::abs(shore_area)) < 1e-9,
            "open and ice meshes do not cover the cell exactly once");
}

void verify_thaw_boundary(const NativeFieldIdentity& field, const AuthoredWaterIdentity& nas)
{
    // The pinned authored Nas footprint audit proves this native-height square.
    // The registered cell and both geometry consumers here are fixtures.
    const WaterFootprintPoint cell[]{
        {-10150, -4446}, {-10132, -4446}, {-10132, -4428}, {-10150, -4428}};
    const WaterFootprint authored{nas, 0.0, cell};
    const RegisteredWaterFootprint registered{authored, field};
    for (const auto radius : {0.5, 2.0, 8.0}) {
        const ThawOpening circle{-10141, -4437, radius};
        const auto mark = MarkedThawOpening::qualify(authored, registered, circle);
        require(mark.has_value(), "could not qualify the native-height test mark");
        const WaterChangeRequest request{field, nas, 8, {IceCover::thick, 0.0, circle}};
        const auto boundary = ThawOpeningBoundary::prepare(*mark, request);
        require(boundary && boundary->matches(request) && boundary->circle() == circle,
                "prepared geometry lost the qualified mark or request");
        const auto shared = std::make_shared<const ThawOpeningBoundary>(*boundary);
        const auto offsets = shared->offsets();
        require(offsets.size() == 64, "opening boundary has the wrong number of edges");
        verify_thaw_partition(*shared, authored);

        // Keep a chamfer and an uneven shoreline inside the audited square.
        // Supply it clockwise with the sequence starting within a wedge.
        const WaterFootprintPoint clipped_cell[]{
            {-10149.9, -4428.0}, {-10132.0, -4428.0}, {-10132.1, -4445.8},
            {-10150.0, -4446.0}, {-10150.0, -4428.3}};
        auto clipped = authored;
        clipped.boundary = clipped_cell;
        verify_thaw_partition(*shared, clipped);
        clipped.level_offset = 1.0;
        require(!shared->partition(clipped), "partition accepted a footprint at a different level");
        clipped = authored;
        ++clipped.body.scene_uuid[0];
        require(!shared->partition(clipped), "partition accepted a footprint for another placement");

        // The render position stream closes implicitly. The collision edge
        // stream lists both endpoints with the opposite winding.
        std::vector<std::array<float, 3>> render;
        std::vector<std::array<float, 4>> collision;
        for (const auto& point : offsets) {
            render.push_back({static_cast<float>(circle.world_x + point.x), 0.0f,
                              static_cast<float>(circle.world_z + point.z)});
        }
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            const auto& a = offsets[i];
            const auto& b = offsets[(i + 1) % offsets.size()];
            require(std::abs(std::hypot(a.x, a.z) - radius) < 1e-12
                        && a.x * b.z - a.z * b.x > 0
                        && radius - std::hypot((a.x + b.x) / 2, (a.z + b.z) / 2) < 0.01,
                    "opening edges are malformed or too far inside the qualified disc");
            collision.push_back({static_cast<float>(circle.world_x + b.x), static_cast<float>(circle.world_z + b.z),
                                 static_cast<float>(circle.world_x + a.x), static_cast<float>(circle.world_z + a.z)});
        }
        for (std::size_t i = 0; i < render.size(); ++i) {
            const auto& a = render[i];
            const auto& b = render[(i + 1) % render.size()];
            require((a[0] != b[0] || a[2] != b[2]) && collision[i] == std::array{b[0], b[2], a[0], a[2]},
                    "render and collision edges disagreed after placement");
        }

        auto parts = prepared_parts(request);
        require(!all_water_parts_prepared(request, parts), "circle alone qualified a thaw opening");
        parts.surface_boundary = shared;
        require(!all_water_parts_prepared(request, parts), "opening qualified without collision geometry");
        parts.collision_boundary = std::make_shared<const ThawOpeningBoundary>(*boundary);
        require(!all_water_parts_prepared(request, parts), "separate geometry reports qualified an opening");
        parts.collision_boundary = shared;
        require(all_water_parts_prepared(request, parts), "shared opening geometry was refused");

        auto changed = request;
        ++changed.revision;
        parts = prepared_parts(changed);
        parts.surface_boundary = parts.collision_boundary = shared;
        require(!all_water_parts_prepared(changed, parts), "stale opening geometry qualified a new request");
        changed = request;
        ++changed.field.generation;
        require(!ThawOpeningBoundary::prepare(*mark, changed), "mark crossed a field lifetime");
        changed = request;
        ++changed.body.scene_uuid[0];
        require(!ThawOpeningBoundary::prepare(*mark, changed), "mark crossed a placement");
        changed = request;
        changed.target.level_offset = 1.0;
        require(!ThawOpeningBoundary::prepare(*mark, changed), "mark crossed a change in height");
        changed = request;
        ++changed.target.opening->world_x;
        require(!ThawOpeningBoundary::prepare(*mark, changed), "mark moved without requalification");
        changed = request;
        changed.target.ice = IceCover::thin;
        require(!ThawOpeningBoundary::prepare(*mark, changed), "opening qualified in non-walkable ice");
    }
}

void verify_water_level_reach(const NativeFieldCapture& field, const AuthoredWaterIdentity& nas)
{
    auto downstream = nas;
    downstream.scene_uuid[0]++;
    const std::array expected{nas, downstream};
    const WaterLevelReach reach{field, 8, expected};
    const auto identity = field.before.identity;
    const WaterChangeRequest rising{identity, nas, 8, {IceCover::thick, 3}};
    const WaterChangeRequest downstream_rising{identity, downstream, 8, {IceCover::solid, 3}};
    const WaterLevelMember upstream_member{
        WaterKind::river, {identity, nas, 7, {IceCover::open, 0}}, rising, prepared_parts(rising)
    };
    const WaterLevelMember downstream_member{
        WaterKind::river, {identity, downstream, 6, {IceCover::solid, 0}}, downstream_rising,
        prepared_parts(downstream_rising)
    };
    std::array members{downstream_member, upstream_member};
    auto batch = prepare_water_level_batch(reach, members);
    require(batch && batch->size() == 2
            && (*batch)[0].expected == upstream_member.committed && (*batch)[0].desired == rising
            && (*batch)[1].expected == downstream_member.committed && (*batch)[1].desired == downstream_rising,
            "a qualified rise lost a member, old state, or requested ice mode");

    auto incomplete = reach;
    incomplete.complete_members = {};
    require(!prepare_water_level_batch(incomplete, members), "accepted an unconfirmed reach");
    require(!prepare_water_level_batch(reach, std::span(members).first(1)), "accepted a missing connected member");
    incomplete = reach;
    const std::array duplicate_expected{nas, nas};
    incomplete.complete_members = duplicate_expected;
    require(!prepare_water_level_batch(incomplete, members), "accepted duplicate expected membership");
    members[0] = upstream_member;
    require(!prepare_water_level_batch(reach, members), "accepted two preparations for one body");
    members[0] = downstream_member;
    members[0].committed.body.root = WaterArchiveRoot::dlc_01;
    require(!prepare_water_level_batch(reach, members), "accepted a same-path placement from another root");
    members[0] = downstream_member;
    members[0].desired.body = nas;
    members[0].parts = prepared_parts(members[0].desired);
    require(!prepare_water_level_batch(reach, members), "allowed a member to prepare another body");
    members[0] = downstream_member;
    members[0].parts.queries->target.level_offset = 0;
    require(!prepare_water_level_batch(reach, members), "accepted a rise with native-height swimming queries");
    members[0] = downstream_member;
    members[0].desired.target.level_offset = 2;
    members[0].parts = prepared_parts(members[0].desired);
    require(!prepare_water_level_batch(reach, members), "accepted a height discontinuity across a seam");
    members[0] = downstream_member;
    members[0].committed.field.generation--;
    require(!prepare_water_level_batch(reach, members), "accepted a recycled field index");
    members[0] = downstream_member;
    members[0].committed.revision = 9;
    require(!prepare_water_level_batch(reach, members), "allowed stale work to overwrite a newer revision");
    members[0].committed.revision = 8;
    require(!prepare_water_level_batch(reach, members), "changed an already committed revision");

    members[0] = downstream_member;
    members[0].committed.target = downstream_rising.target;
    members[0].parts = {};
    batch = prepare_water_level_batch(reach, members);
    require(batch && batch->size() == 2 && (*batch)[1].expected == members[0].committed,
            "dropped the unchanged downstream member from the compare-before-commit guards");
    members[1].committed.target = rising.target;
    members[1].parts = {};
    batch = prepare_water_level_batch(reach, members);
    require(batch && batch->empty(), "scheduled a batch for a reach already at the requested height");

    members = {downstream_member, upstream_member};
    members[0].kind = WaterKind::sea;
    members[0].committed.target = {IceCover::open, 0};
    members[0].desired.target = {IceCover::open, 0};
    members[0].parts = {};
    require(!prepare_water_level_batch(reach, members), "allowed a raised surface to meet an anchored sea seam");
    members[0].desired.target.level_offset = 3;
    members[0].parts = prepared_parts(members[0].desired);
    require(!prepare_water_level_batch(reach, members), "raised the sea to force the seam to match");
    members[0].desired.target.level_offset = 0;
    members[1].committed.target = rising.target;
    members[1].desired.target = {IceCover::open, 0};
    members[1].parts = prepared_parts(members[1].desired);
    batch = prepare_water_level_batch(reach, members);
    require(batch && batch->size() == 2 && (*batch)[0].desired.target == WaterTarget{IceCover::open, 0}
            && (*batch)[1].expected.target == WaterTarget{IceCover::open, 0},
            "could not restore the native level at a continuous sea seam");

    incomplete = reach;
    incomplete.field.after.transition_phase = 0x17;
    require(!prepare_water_level_batch(incomplete, members), "accepted a field change during the batch capture");
}

void verify_water_level_publication(const NativeFieldCapture& field, const AuthoredWaterIdentity& nas)
{
    // Placement identities are authored. Reach closure and every publication
    // outcome in this fixture are simulated.
    const AuthoredWaterIdentity middle{
        WaterArchiveRoot::base, "leveldata/hda/hda_2e89776c5ed808ee448dded30.pami",
        {0x6c, 0x77, 0x89, 0x2e, 0xee, 0x08, 0xd8, 0x5e, 0xd3, 0xde, 0x8d, 0x44, 0, 0, 0, 0}
    };
    const AuthoredWaterIdentity downstream{
        WaterArchiveRoot::base, "leveldata/hda/hda_e0b12e465205008d30.pami",
        {0x46, 0x2e, 0xb1, 0xe0, 0x8d, 0, 0x05, 0x52, 0x03, 0, 0, 0, 0, 0, 0, 0}
    };
    const std::array bodies{nas, middle, downstream};
    const WaterLevelReach reach{field, 12, bodies};
    std::array<WaterLevelMember, 3> members{};
    for (std::size_t i = 0; i < members.size(); ++i) {
        const WaterChangeRequest committed{field.before.identity, bodies[i], 10, {IceCover::open, 0}};
        const WaterChangeRequest desired{field.before.identity, bodies[i], 12, {IceCover::thick, 3}};
        members[i] = {WaterKind::river, committed, desired, prepared_parts(desired)};
    }
    const auto prepared = prepare_water_level_batch(reach, members);
    require(prepared && prepared->size() == 3, "three-body reach did not prepare");

    const auto original = std::array{members[0].committed, members[1].committed, members[2].committed};
    const auto raised = std::array{members[0].desired, members[1].desired, members[2].desired};
    struct PublishedState {
        std::array<WaterChangeRequest, 3> visible;
        std::array<WaterChangeRequest, 3> physical;
    };
    PublishedState active{original, original};
    const auto attempt = [&](const WaterLevelReach& fresh_reach,
                             const std::array<WaterLevelMember, 3>& fresh, bool staging_failed = false) {
        if (!revalidate_water_level_batch(*prepared, fresh_reach, fresh)) {
            return false;
        }
        auto staged = active;
        for (const auto& change : *prepared) {
            const auto body = std::ranges::find(bodies, change.expected.body);
            require(body != bodies.end(), "fixture lost a placement");
            const auto i = static_cast<std::size_t>(body - bodies.begin());
            staged.visible[i] = change.desired;
            staged.physical[i] = change.desired;
        }
        if (staging_failed) {
            return false;
        }
        active = staged;
        return true;
    };
    const auto preserved = [&] { return active.visible == original && active.physical == original; };

    auto fresh = members;
    fresh[1].parts.collision.reset();
    require(!attempt(reach, fresh) && preserved(), "lost collision changed the published reach");
    fresh = members;
    fresh[1].committed.revision++;
    require(!attempt(reach, fresh) && preserved(), "a member changed after preparation");
    fresh = members;
    auto changed_reach = reach;
    auto changed_bodies = bodies;
    changed_bodies[2].scene_uuid[0]++;
    changed_reach.complete_members = changed_bodies;
    fresh[2].committed.body = changed_bodies[2];
    fresh[2].desired.body = changed_bodies[2];
    fresh[2].parts = prepared_parts(fresh[2].desired);
    require(prepare_water_level_batch(changed_reach, fresh).has_value()
            && !attempt(changed_reach, fresh) && preserved(), "substituted placement reused the old batch");

    fresh = members;
    auto new_lifetime = reach;
    new_lifetime.field.before.identity.generation++;
    new_lifetime.field.after.identity = new_lifetime.field.before.identity;
    new_lifetime.field.normal_completion = new_lifetime.field.before.identity;
    for (auto& member : fresh) {
        member.committed.field = new_lifetime.field.before.identity;
        member.desired.field = new_lifetime.field.before.identity;
        member.parts = prepared_parts(member.desired);
    }
    require(prepare_water_level_batch(new_lifetime, fresh).has_value()
            && !attempt(new_lifetime, fresh) && preserved(), "reloaded field reused the old batch");

    fresh = members;
    auto newer = reach;
    newer.revision++;
    for (auto& member : fresh) {
        member.desired.revision = newer.revision;
        member.parts = prepared_parts(member.desired);
    }
    require(!attempt(newer, fresh) && preserved(), "newer request accepted an older prepared batch");
    require(!attempt(reach, members, true) && preserved(), "failed staging changed the published reach");

    fresh = {members[2], members[0], members[1]};
    const std::array reordered_bodies{downstream, middle, nas};
    auto reordered = reach;
    reordered.complete_members = reordered_bodies;
    require(attempt(reordered, fresh) && active.visible == raised && active.physical == raised,
            "retry with the same reordered membership did not publish together");
    for (auto& member : members) {
        member.committed = member.desired;
        member.parts = {};
    }
    require(!attempt(reach, members) && active.visible == raised && active.physical == raised,
            "retry re-published an already committed height batch");
}

void verify_seasonal_climate(std::span<const std::uint8_t> baseline)
{
    const auto pixels = baseline.subspan(128);
    const ClimateUploadObservation upload{
        "0002/texture/climate_texture_1.dds", ClimateUploadFormat::rgba8,
        climate_side, climate_side, 1, 0, 0, climate_side * 4, pixels
    };
    const NativeFieldIdentity identity{11, 4};
    const NativeFieldState terminal{identity, 0x18};
    std::array<std::uint8_t, native_field_time_bytes> time{};
    time[0] = 61;
    NativeFieldCapture field{terminal, terminal, identity, time};
    constexpr ClimateTexelRect area{125, 307, 134, 316};
    CalendarSettings settings{};

    const auto verify_plan = [&](Season season, int delta, bool fixed) {
        const auto plan = prepare_seasonal_climate_plan(settings, field, baseline, upload, area);
        require(plan && plan->field == identity && plan->calendar.season == season
                && plan->calendar.day.has_value() != fixed, "wrong climate field or calendar");
        const auto& transfer = plan->transfer;
        require(transfer.cpu_words.size() == climate_texels && transfer.rgba_rows.size() == pixels.size(),
                "the prepared CPU and render extents differ");
        for (std::size_t row = 0; row < climate_side; ++row) {
            for (std::size_t column = 0; column < climate_side; ++column) {
                const std::size_t at = (row * climate_side + column) * 4;
                const bool inside = row >= area.top && row < area.bottom && column >= area.left && column < area.right;
                const auto high = static_cast<std::uint32_t>(std::clamp(pixels[at] + (inside ? delta : 0), 0, 255));
                require(transfer.rgba_rows[at] == high
                        && std::ranges::equal(pixels.subspan(at + 1, 3), std::span(transfer.rgba_rows).subspan(at + 1, 3)),
                        "the render shift touched an unexpected channel or texel");
                const auto word = (high << 24) | (std::uint32_t{pixels[at + 1]} << 16)
                    | (std::uint32_t{pixels[at + 2]} << 8) | pixels[at + 3];
                require(transfer.cpu_words[(climate_side - 1 - row) * climate_side + column] == word,
                        "the CPU word differs from the prepared render pixel");
            }
        }
    };
    verify_plan(Season::winter, -31, false);
    field.registered_time = {};
    require(!prepare_seasonal_climate_plan(settings, field, baseline, upload, area),
            "automatic climate prepared without a registered day");
    settings.fixed_season = Season::winter;
    verify_plan(Season::winter, -61, true);
    settings.fixed_season = Season::summer;
    verify_plan(Season::summer, 10, true);
    settings.fixed_season = Season::winter;
    verify_plan(Season::winter, -61, true);

    auto changed = upload;
    changed.asset = "0015/terrain/global/climate_texture_1.dds";
    require(!prepare_seasonal_climate_plan(settings, field, baseline, changed, area),
            "the climate plan admitted the terrain texture");
    std::vector<std::uint8_t> drifted(pixels.begin(), pixels.end());
    drifted.back() ^= 1;
    changed = upload;
    changed.bytes = drifted;
    require(!prepare_seasonal_climate_plan(settings, field, baseline, changed, area),
            "the climate plan used an altered original upload");
    require(!prepare_seasonal_climate_plan(settings, field, baseline, upload, {125, 307, 513, 316}),
            "the climate plan used an out-of-bounds region");
    field.after.identity.generation++;
    require(!prepare_seasonal_climate_plan(settings, field, baseline, upload, area),
            "fixed climate accepted a field that changed during capture");
}

struct ReplaySettings {
    std::optional<CalendarSettings> calendar;
    std::optional<CalendarSettings> fixed;
    std::optional<CalendarSettings> refused;
    std::optional<WaterPreferences> startup_water;
};

ReplaySettings replay_settings()
{
    std::istringstream calendar("[pywel-calendar-v1]\nseason=calendar\n");
    std::istringstream fixed("[pywel-calendar-v1]\nseason=winter\n");
    std::istringstream refused("[pywel-calendar-v1]\nseason=invalid\n");
    return {read_calendar_profile(calendar).settings, read_calendar_profile(fixed).settings,
            read_calendar_profile(refused).settings, WaterPreferences{IceCover::thin, 0.5}};
}

#ifdef _WIN32
ReplaySettings replay_settings(const std::filesystem::path& image, const std::filesystem::path& directory)
{
    const auto calendar = inspect_startup(image, directory / "calendar");
    const auto fixed = inspect_startup(image, directory / "fixed");
    const auto refused = inspect_startup(image, directory / "malformed");
    require(calendar.host == HostStatus::matching_disk_profile
            && calendar.calendar == StartupCalendarStatus::waiting_for_day
            && fixed.calendar == StartupCalendarStatus::fixed_season
            && refused.calendar == StartupCalendarStatus::invalid_profile, "unexpected bootstrap replay results");
    std::optional<WaterPreferences> startup_water;
    if (fixed.water != StartupWaterStatus::default_water) {
        require(fixed.water == StartupWaterStatus::profile_loaded
                && fixed.water_preferences == WaterPreferences{IceCover::thin, 0.5},
                "could not read the retained startup water preference");
        startup_water = fixed.water_preferences;
    }
    return {calendar.profile.settings, fixed.profile.settings, refused.profile.settings, startup_water};
}
#endif

struct SessionFieldFixture {
    std::array<std::uint8_t, 0x1270> owner{};
    std::array<std::uint8_t, 0x24d> controller{};
    std::array<std::uint8_t, 0x28> producer{};
    std::array<std::uint8_t, 8> wrapper{};
    std::array<std::uint8_t, 0x2bc> field{};
    NativeClientFieldCopy copy{
        0x140000000, {0x110000, owner}, {0x120000, controller}, {0x130000, producer},
        {0x140000, wrapper}, {0x150000, field}
    };
    const NativeFieldClockBuild build;
    const bool updated;
    const NativeFieldClockSites sites;
    const std::size_t terminal_depth, select_index, select_helper_frame;
    const std::uint32_t select_helper_return, clear_helper_return, alternate_return;
    NativeFieldSite select{0xaaae2f, 0x85724e, copy.field.address};
    NativeFieldSite clear{0x98308df, 0x85711c, copy.field.address};
    NativeFieldSite complete{0x8565ed, 0xbdffc2, copy.controller.address};
    NativeFieldSite clock{0x22a9bf2, 0xb4091d, copy.field.address};
    NativeClientFrameCall call{native_field_owner_update_call, 0x100000, copy.frame_owner.address};
    std::array<std::uint8_t, 0x30> frame_context{};
    std::array<std::uint8_t, 0xbd0> stack{};
    std::array<std::uint8_t, 0x6b> entry{};
    static constexpr std::uint64_t getter_stack = 0x160000;
    static constexpr std::uint64_t caller_stack = getter_stack + 0x1e0;
    static constexpr std::uint64_t entry_address = 0x170000;
    static constexpr std::uint64_t select_stack = caller_stack - 0xbd0;
    static constexpr std::size_t getter_offset = getter_stack - select_stack;

    explicit SessionFieldFixture(NativeFieldClockBuild profile = NativeFieldClockBuild::retained)
        : build(profile), updated(profile == NativeFieldClockBuild::steam_26776744), sites(native_field_clock_sites(profile)),
          terminal_depth(updated ? 0x1e0 : 0x1f0), select_index(updated ? 0x918 : 0x920),
          select_helper_frame(updated ? 0x9e8 : 0x9d8), select_helper_return(updated ? 0x88316e : 0x8560fe),
          clear_helper_return(updated ? 0x8830e2 : 0x85606e), alternate_return(updated ? 0x94cf9ae : 0x965263e)
    {
        if (updated) {
            select = {sites.selection_store, 0x8843c2, copy.field.address};
            clear = {sites.clear_store, 0x88428c, copy.field.address};
            complete = {sites.completion_store, sites.transition_return(), copy.controller.address};
            clock = {sites.clock_store, 0xb783ed, copy.field.address};
            call.call_rva = sites.owner_update_call;
        }
        put(owner, 0x11a0, copy.time_producer.address);
        put(owner, 0x11c0, copy.controller.address);
        put(owner, updated ? 0x1268 : 0x1260, copy.wrapper.address);
        put(controller, updated ? 0x1b0 : 0xc0, copy.wrapper.address);
        put(producer, 0x18, copy.controller.address);
        put(producer, 0x20, copy.wrapper.address);
        put(wrapper, 0, copy.field.address);
        put(field, 0, copy.image_base + (updated ? 0x59ce8a8 : 0x594db40));
        put(frame_context, 0x28, copy.frame_owner.address);
        put(stack, getter_offset + 0x60, copy.time_producer.address);
        put(stack, getter_offset + 0x68, copy.image_base + clock.return_rva);
        put(stack, getter_offset + 0x70, std::uint16_t{4});
        put(stack, getter_offset + 0xe8, copy.image_base + (updated ? 0xa6030d : 0xa2f4ad));
        put(stack, getter_offset + 0x100, copy.frame_owner.address);
        put(stack, updated ? 0x8d0 : 0x900, copy.controller.address);
        put(stack, 0x908, copy.image_base + select.return_rva);
        put(stack, select_index, std::uint16_t{4});
        put(stack, updated ? 0x9c0 : 0x9b0, copy.controller.address);
        put(stack, select_helper_frame, copy.image_base + select_helper_return);
        put(stack, 0xba0, call.frame_context);
        entry[0x6a] = 1;
    }

    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
    {
        auto& f = *static_cast<SessionFieldFixture*>(context);
        for (const auto& range : {f.copy.frame_owner, f.copy.controller, f.copy.time_producer, f.copy.wrapper,
                                  f.copy.field, CopiedNativeBytes{f.call.frame_context, f.frame_context},
                                  CopiedNativeBytes{select_stack, f.stack}, CopiedNativeBytes{entry_address, f.entry}}) {
            if (address < range.address) {
                continue;
            }
            const auto offset = address - range.address;
            if (offset <= range.bytes.size() && bytes.size() <= range.bytes.size() - offset) {
                std::memcpy(bytes.data(), range.bytes.data() + offset, bytes.size());
                return bytes.size();
            }
        }
        return 0;
    }

    ClientFieldFrame snapshot(std::uint16_t index, std::uint8_t phase, std::uint16_t previous = 0)
    {
        put(field, 0x2ba, index);
        put(field, 0x2b8, previous);
        controller[updated ? 0x24c : 0x15c] = phase;
        const auto result = ClientFieldFrame::admit(copy, build);
        require(result.has_value(), "valid copied route refused in the session replay");
        return *result;
    }
};

void verify_ordered_field_stream(const OriginalClimateMap& original, ClimateTexelRect area,
                                 const ReplaySettings& profiles, NativeFieldClockBuild build)
{
    constexpr std::uint64_t thread = 71;
    SeasonSession session(profiles.calendar, build);
    SeasonFieldStream stream(session, 0x140000000, thread);
    SessionFieldFixture native(build);
    const auto sites = native.sites;
    std::uint64_t ordinal = 0;
    const auto next = [&] { return FieldEventOrder{thread, ++ordinal}; };
    const NativeClientFrameCall transition{
        sites.transition_call, native.call.frame_context, native.copy.controller.address};
    const auto open = [&] {
        put(native.stack, 0xbc8, native.copy.image_base + sites.transition_return());
        return stream.begin_transition(next(), transition, native.caller_stack, native.read, &native);
    };
    const auto close = [&](std::uint32_t site = 0) {
        return stream.finish_transition(next(), site ? site : sites.transition_return(), native.caller_stack, native.read, &native);
    };
    const auto update = [&] {
        put(native.stack, 0xbc8, native.copy.image_base + sites.owner_update_return());
        return stream.begin_update(next(), native.call, native.caller_stack, native.read, &native);
    };
    const auto begin = [&] { return open() && close() && update(); };
    const auto finish = [&](std::uint32_t site = 0) {
        return stream.finish_update(next(), site ? site : sites.owner_update_return(), native.caller_stack, native.read, &native);
    };
    const NativeFieldStoreRegisters select_regs{native.select.write_rva, native.select_stack,
        0, native.select_stack + 0x100, 4, 0, native.copy.field.address};
    const NativeFieldStoreRegisters complete_regs{native.complete.write_rva, native.caller_stack - native.terminal_depth,
        0, 0, 0, native.copy.controller.address, 0};
    const auto store = [&](const NativeFieldStoreRegisters& registers) {
        return stream.begin_store(next(), registers, native.read, &native);
    };
    const auto stored = [&](const NativeFieldStoreRegisters& registers, std::uint32_t bytes) {
        const auto site = registers.write_rva == sites.completion_store
            ? sites.completion_continuation : registers.write_rva + bytes;
        return stream.finish_store(next(), site, registers.stack, native.read, &native);
    };
    const auto select = [&] {
        put(native.stack, native.select_index, std::uint16_t{4});
        put(native.stack, native.select_helper_frame, native.copy.image_base + native.select_helper_return);
        native.snapshot(0xffff, 9);
        require(open() && store(select_regs), "ordered stream refused the native select store");
        native.snapshot(4, 9);
        const auto selection = stored(select_regs, 8);
        require(selection && close() && !update(), "selection reached the planner before ordinary completion");
        return selection;
    };
    const auto complete = [&] {
        native.snapshot(4, 0x17);
        require(open() && store(complete_regs), "ordered stream refused the native terminal store");
        native.snapshot(4, 0x18);
        const auto selection = stored(complete_regs, 8);
        if (selection) {
            require(close(), "ordinary completion could not return through the outer frame");
        }
        return selection;
    };
    NativeRegisteredClockStore clock{native.clock.write_rva, native.getter_stack, native.getter_stack + 0xe0,
        native.entry_address, native.clock.receiver, native.getter_stack + 0xa0, {}};
    clock.record[0] = 64;
    clock.record[4] = 17;
    clock.record[16] = 42;
    put(native.entry, 0x48, clock.record);
    const auto capture = [&](const NativeRegisteredClockStore& current) {
        return stream.registered_clock(next(), current, native.read, &native);
    };

    const auto first = select();
    require(first && !begin() && !finish(), "an open selection reached planning before ordinary completion");
    if (sites.shared_completion_continuation()) {
        require(open() && !stream.finish_store(next(), sites.completion_continuation, complete_regs.stack,
                                                 native.read, &native)
                && close() && !update(), "a shared continuation without the terminal write admitted a field");
    }
    require(complete() == first, "ordered ordinary completion did not admit the field");
    require(!stream.begin_store({thread + 1, ordinal + 1}, select_regs, native.read, &native)
            && !stream.begin_store({thread, ordinal}, select_regs, native.read, &native),
            "foreign thread or duplicate write was admitted");
    auto foreign_clock = clock;
    foreign_clock.producer_frame -= 8;
    require(update() && !capture(foreign_clock) && capture(clock),
            "registered clock was not tied to the open owner update stack");
    native.entry[0x48] = 124;
    const auto winter = finish();
    require(winter && winter->sequence == ordinal && winter->clock && winter->clock->record[0] == 64
            && winter->selection == *first, "ordered frame lost the clock copy or original field");
    const auto winter_plan = session.plan(*winter, {}, original, area);
    require(winter_plan && winter_plan->climate && winter_plan->world.calendar
            && winter_plan->time && winter_plan->time->field() == winter->selection.selection.identity
            && winter_plan->time->milliseconds() == 64ULL * 86400000 + 17 * 3600000 + 42
            && winter_plan->world.calendar->season == Season::winter
            && session.prepare_climate(*winter_plan->climate, original).has_value(),
            "ordered frame did not drive the existing planner");

    ++ordinal;
    require(!begin() && !session.prepare_climate(*winter_plan->climate, original) && !finish(),
            "a skipped event left old work eligible");
    require(!complete() && !begin() && !finish(), "completion alone revived a generation after a gap");
    const auto second = select();
    require(second && second != first && complete() == second && update(),
            "reused field could not recover after new selection and ordinary completion");
    require(!capture(clock), "a changed registry payload supplied the clock");
    const auto no_day = finish();
    require(no_day && !no_day->clock && !session.plan(*no_day, {}, original, area),
            "a failed registered observation reused the prior frame's day");

    const NativeFieldStoreRegisters alternate{sites.alternate_store, native.select_stack, 0, 0,
                                                native.copy.controller.address, 0, 0};
    put(native.stack, 0x58, native.copy.image_base + native.alternate_return);
    stream.alternate_store(next(), alternate, native.read, &native);
    require(!begin() && !finish(), "alternate completion left the prior generation eligible");
    const auto third = select();
    require(third && complete() == third && update() && !finish(sites.owner_update_call)
            && !begin() && !finish(), "wrong return site failed to retire the open field");

    const auto fourth = select();
    require(fourth && complete() == fourth && update(), "failed to establish the route for the loss replay");
    put(native.frame_context, 0x28, std::uint64_t{0});
    require(!finish(), "a lost current owner still produced an ordered frame");
    put(native.frame_context, 0x28, native.copy.frame_owner.address);
    require(!begin() && !finish(), "restoring route memory revived an old selection");

    const auto fifth = select();
    put(native.entry, 0x48, clock.record);
    require(fifth && complete() == fifth && update() && capture(clock) && !capture(clock) && !finish(),
            "multiple registered stores within one owner update yielded a frame");
    const auto sixth = select();
    require(sixth && complete() == sixth && update(), "explicit-gap test did not establish a fresh field");
    stream.gap(next());
    require(!finish() && !begin(), "explicit capture loss left a field or clock eligible");

    const auto seventh = select();
    require(seventh && complete() == seventh && update() && finish(), "clear test did not establish a field");
    const auto clear_offset = 0xbd0 - native.terminal_depth - 0x130;
    const NativeFieldStoreRegisters clear_regs{native.clear.write_rva, native.select_stack + clear_offset,
                                                 4, native.copy.field.address, 0, 0, 0};
    put(native.stack, clear_offset + 0x70, native.copy.controller.address);
    put(native.stack, clear_offset + 0x88, native.copy.image_base + native.clear.return_rva);
    put(native.stack, clear_offset + 0xf8, native.copy.controller.address);
    put(native.stack, clear_offset + 0x128, native.copy.image_base + native.clear_helper_return);
    native.snapshot(4, 0x18, 4);
    require(open() && store(clear_regs), "clear store refused the copied old index");
    native.snapshot(0xffff, 0x18, 4);
    require(!stored(clear_regs, 9) && close() && !update() && !begin() && !finish(),
            "a current clear left its field eligible");

    const auto eighth = select();
    native.snapshot(4, 0x16);
    require(eighth && open() && !store(complete_regs) && !close() && !update(),
            "terminal site alone replaced the ordinary edge");
    require(!store(select_regs), "a store without a parent transition was admitted");
    require(open() && !close(sites.owner_update_return()) && !update(),
            "wrong transition return left its update eligible");

    const auto ninth = select();
    require(ninth && complete() == ninth, "owner-update boundary test did not qualify the field");
    require(!stream.begin_update(next(), native.call, native.caller_stack + 8, native.read, &native)
            && !begin() && !finish(), "a mismatched owner-update stack reused the previous transition");

    const auto tenth = select();
    require(tenth && complete() == tenth, "state boundary test did not qualify the field");
    native.snapshot(4, 0x18, 3);
    require(!update() && !begin() && !finish(), "changed post-transition state reused the previous route");

    native.snapshot(0xffff, 9);
    require(open() && store(select_regs) && !close() && !stored(select_regs, 8) && !update(),
            "a missing store continuation allowed the frame to finish");
}

#ifdef _WIN32
CONTEXT make_windows_field_context(const CopiedFieldContext& context)
{
    CONTEXT native{};
    native.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    native.EFlags = 0xad7;
    native.Rip = context.rip;
    native.Rsp = context.rsp;
    native.Rax = context.rax;
    native.Rbx = context.rbx;
    native.Rcx = context.rcx;
    native.Rbp = context.rbp;
    native.Rdi = context.rdi;
    native.R13 = context.r13;
    native.R14 = context.r14;
    return native;
}

void verify_windows_field_context()
{
    const CopiedFieldContext expected{0x1422a9bf2, 0x1000, 0x2000, 0x3000, 0x4000,
                                      0x5000, 0x6000, 0x7000, 0x8000, std::nullopt};
    auto native = make_windows_field_context(expected);
    native.ContextFlags |= CONTEXT_FLOATING_POINT | CONTEXT_XSTATE;
    std::array<std::uint8_t, native_field_time_bytes> vector{};
    for (std::size_t i = 0; i < vector.size(); ++i) {
        vector[i] = static_cast<std::uint8_t>(i + 1);
    }
    std::memcpy(&native.Xmm0, vector.data(), sizeof(native.Xmm0));
    const auto upper = std::span(vector).subspan(sizeof(native.Xmm0));
    constexpr auto avx_mask = std::uint64_t{1} << XSTATE_AVX;
    std::array<std::uint8_t, sizeof(native)> before{};
    std::memcpy(before.data(), &native, before.size());
    const auto copy = copy_windows_field_context(native, avx_mask, upper);
    require(copy && copy->rip == expected.rip && copy->rsp == expected.rsp && copy->rax == expected.rax
            && copy->rbx == expected.rbx && copy->rcx == expected.rcx && copy->rbp == expected.rbp
            && copy->rdi == expected.rdi && copy->r13 == expected.r13 && copy->r14 == expected.r14
            && copy->ymm0 == vector && std::memcmp(before.data(), &native, before.size()) == 0,
            "Windows context did not preserve registers and flags or join the two YMM0 lanes");
    const auto without_avx = copy_windows_field_context(native, 0, upper);
    const auto short_lane = copy_windows_field_context(native, avx_mask, upper.first(15));
    require(without_avx && !without_avx->ymm0 && short_lane && !short_lane->ymm0,
            "missing or partial AVX state supplied a day payload");

    for (DWORD flags : {CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT,
                         CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_XSTATE}) {
        native.ContextFlags = flags;
        const auto unavailable = copy_windows_field_context(native, avx_mask, upper);
        require(unavailable && !unavailable->ymm0, "missing Windows vector state accepted");
    }
    native.ContextFlags = CONTEXT_CONTROL;
    require(!copy_windows_field_context(native), "a control-only context supplied integer registers");
    native.ContextFlags = CONTEXT_INTEGER;
    require(!copy_windows_field_context(native), "an integer-only context supplied RIP and RSP");
    native.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    native.Rsp = 0;
    require(!copy_windows_field_context(native), "an empty Windows stack pointer entered the field stream");
}
#endif

void verify_field_capture_ingress(const OriginalClimateMap& original, ClimateTexelRect area,
                                  const ReplaySettings& profiles, NativeFieldClockBuild build)
{
    constexpr std::uint64_t thread = 71;
    SeasonSession calendar(profiles.calendar, build);
    FieldCaptureIngress ingress(calendar, 0x140000000, thread);
    SessionFieldFixture native(build);
    const auto sites = native.sites;

    const auto frame = [&](auto& capture, SessionFieldFixture& f, bool include_clock,
                           NativeRangeReader return_reader = nullptr, void* return_context = nullptr,
                           bool continue_selection = false) {
        const auto packet = [&](std::uint32_t rva, std::uint64_t stack) {
            CopiedFieldContext context{};
            context.rip = f.copy.image_base + rva;
            context.rsp = stack;
            return context;
        };
        const auto send = [&](const CopiedFieldContext& context) {
#ifdef _WIN32
            auto native = make_windows_field_context(context);
            std::span<const std::uint8_t> upper;
            std::uint64_t mask = 0;
            if (context.ymm0) {
                native.ContextFlags |= CONTEXT_FLOATING_POINT | CONTEXT_XSTATE;
                mask = std::uint64_t{1} << XSTATE_AVX;
                std::memcpy(&native.Xmm0, context.ymm0->data(), sizeof(native.Xmm0));
                upper = std::span(*context.ymm0).subspan(sizeof(native.Xmm0));
            }
            const auto snapshot = copy_windows_field_context(native, mask, upper);
            require(snapshot.has_value(), "Windows fixture lost its integer context");
            return capture.observe(thread, *snapshot, f.read, &f);
#else
            return capture.observe(thread, context, f.read, &f);
#endif
        };
        const auto open = [&] {
            put(f.stack, 0xbc8, f.copy.image_base + sites.transition_return());
            auto context = packet(sites.transition_call, f.caller_stack);
            context.r13 = f.call.frame_context;
            context.rcx = f.copy.controller.address;
            require(!send(context), "transition entry yielded a planning frame");
        };
        const auto owner_call = [&] {
            require(!send(packet(sites.transition_return(), f.caller_stack)),
                    "transition return yielded a planning frame");
            put(f.stack, 0xbc8, f.copy.image_base + sites.owner_update_return());
            auto context = packet(sites.owner_update_call, f.caller_stack);
            context.r13 = f.call.frame_context;
            context.rcx = f.copy.frame_owner.address;
            require(!send(context), "owner call yielded a planning frame before its return");
        };

        if (!continue_selection) {
            f.snapshot(0xffff, 9);
            open();
            auto selected = packet(sites.selection_store, f.select_stack);
            selected.rbp = f.select_stack + 0x100;
            selected.rdi = 4;
            selected.r14 = f.copy.field.address;
            require(!send(selected), "selection store yielded a planning frame");
            f.snapshot(4, 9);
            require(!send(packet(sites.selection_next(), f.select_stack)), "selection yielded a ready field");
            owner_call();
            require(!send(packet(sites.owner_update_return(), f.caller_stack)),
                    "owner return without ordinary completion yielded a ready field");

            f.snapshot(4, 0x17);
            open();
            auto terminal = packet(sites.completion_store, f.caller_stack - f.terminal_depth);
            terminal.r13 = f.copy.controller.address;
            require(!send(terminal), "ordinary pre-store yielded a planning frame");
            f.snapshot(4, 0x18);
            require(!send(packet(sites.completion_continuation, terminal.rsp)), "terminal store yielded a planning frame");
        } else {
            open();
        }
        owner_call();

        auto clock = packet(sites.clock_store, f.getter_stack);
        clock.rbp = f.getter_stack + 0xe0;
        clock.rax = f.entry_address;
        clock.rbx = f.copy.field.address;
        clock.rdi = f.getter_stack + 0xa0;
        std::array<std::uint8_t, native_field_time_bytes> time{};
        time[0] = 64;
        if (include_clock) {
            clock.ymm0 = time;
        }
        put(f.entry, 0x48, time);
        require(!send(clock) && clock.rbx == f.copy.field.address
                && (!include_clock || clock.ymm0 == time), "clock event changed the copied context or published early");
        const auto returning = packet(sites.owner_update_return(), f.caller_stack);
        return return_reader ? capture.observe(thread, returning, return_reader, return_context) : send(returning);
    };

    std::size_t ignored_reads = 0;
    const auto count_reads = [](void* context, std::uint64_t, std::span<std::uint8_t>) noexcept -> std::size_t {
        ++*static_cast<std::size_t*>(context);
        return 0;
    };
    CopiedFieldContext foreign{};
    foreign.rip = native.copy.image_base + sites.owner_update_call;
    require(!ingress.observe(thread + 1, foreign, count_reads, &ignored_reads)
            && ingress.allow_planning(thread) && !ingress.allow_planning(thread + 1) && ignored_reads == 0,
            "an unrelated foreign frame poisoned the selected stream or read memory");
    const auto captured = frame(ingress, native, true);
    require(captured && captured->clock && captured->clock->record[0] == 64 && ingress.allow_planning(thread),
            "native context dispatch did not deliver a qualified clock frame");
    const auto planned = calendar.plan(*captured, {}, original, area);
    require(planned && planned->climate && calendar.prepare_climate(*planned->climate, original).has_value(),
            "native context frame did not reach the planner");

    foreign.rip = native.copy.image_base + sites.alternate_store;
    require(!ingress.observe(thread + 1, foreign, count_reads, &ignored_reads) && ignored_reads == 0
            && !ingress.allow_planning(thread) && !calendar.prepare_climate(*planned->climate, original),
            "foreign lifecycle write did not retire the owner field");
    foreign.rip = native.copy.image_base + sites.transition_call;
    require(!ingress.observe(thread, foreign, count_reads, &ignored_reads) && ignored_reads == 0,
            "a capture with unqualified cross-thread writes resumed");

    SeasonSession fixed(profiles.fixed, build);
    FieldCaptureIngress fixed_ingress(fixed, 0x140000000, thread);
    SessionFieldFixture fixed_native(build);
    const auto without_avx = frame(fixed_ingress, fixed_native, false);
    require(without_avx && !without_avx->clock && fixed.plan(*without_avx, {}, original, area).has_value(),
            "missing copied AVX state blocked the fixed season or fabricated a day");

    SeasonSession interrupted(profiles.calendar, build);
    FieldCaptureIngress interrupted_ingress(interrupted, 0x140000000, thread);
    SessionFieldFixture interrupted_native(build);
    struct LossFixture {
        FieldCaptureIngress& capture;
        SessionFieldFixture& native;
    } loss{interrupted_ingress, interrupted_native};
    const auto lose = [](void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept {
        const auto& state = *static_cast<LossFixture*>(context);
        state.capture.report_loss();
        return state.native.read(&state.native, address, bytes);
    };
    require(!frame(interrupted_ingress, interrupted_native, true, lose, &loss)
            && !interrupted_ingress.allow_planning(thread), "loss while copying the owner return delivered a stale frame");

    FieldObserverCallbacks previous(profiles.calendar, 0x140000000, thread, {}, build);
    SessionFieldFixture previous_native(build);
    const auto queued = frame(previous, previous_native, true);
    require(queued && queued->frame().clock && !previous.can_reclaim(true),
            "an active callback lifetime was reclaimed or failed to observe the frame");
    previous.close();
    require(!previous.queue_calendar_settings(*profiles.fixed)
            && !previous.plan(thread, *queued, {}, original, area) && !previous.can_reclaim(false)
            && previous.can_reclaim(true), "close did not separate capture drain from native relay drain");

    FieldObserverCallbacks replacement(profiles.calendar, 0x140000000, thread, {}, build);
    SessionFieldFixture replacement_native(build);
    const auto fresh = frame(replacement, replacement_native, true);
    require(fresh && fresh->frame().selection == queued->frame().selection
            && !replacement.plan(thread, *queued, {}, original, area)
            && replacement.plan(thread, *fresh, {}, original, area).has_value(),
            "a stale frame from the same native route entered the replacement callback lifetime");

    CalendarProfileSaves saved_profiles;
    FieldObserverCallbacks edited(profiles.calendar, 0x140000000, thread, {}, build, saved_profiles);
    SessionFieldFixture edited_native(build);
    const auto edit_frame = frame(edited, edited_native, true);
    require(edit_frame.has_value(), "settings queue fixture could not capture a field");
    bool queued_latest = false;
    {
        std::jthread menu_thread([&] {
            CalendarSettings spring = *profiles.fixed;
            spring.fixed_season = Season::spring;
            CalendarSettings invalid = *profiles.calendar;
            invalid.season_days.fill(0);
            queued_latest = edited.queue_calendar_settings(spring)
                && edited.queue_calendar_settings(*profiles.fixed)
                && !edited.queue_calendar_settings(invalid);
        });
    }
    require(queued_latest && !edited.plan(thread + 1, *edit_frame, {}, original, area),
            "settings queue rejected a valid draft, accepted an invalid draft or let a foreign frame consume it");
    const auto edited_plan = edited.plan(thread, *edit_frame, {}, original, area);
    require(edited_plan && edited_plan->world.calendar
            && edited_plan->world.calendar->season == *profiles.fixed->fixed_season
            && !edited_plan->world.calendar->day,
            "frame owner did not use the confirmed fixed selection");
    const auto skipped = frame(edited, edited_native, true, nullptr, nullptr, true);
    const auto latest = frame(edited, edited_native, true, nullptr, nullptr, true);
    require(skipped && latest && skipped->frame().selection == latest->frame().selection
            && skipped->frame().sequence < latest->frame().sequence,
            "fixture failed to capture successive frames of the same field");
    require(saved_profiles.save(*profiles.calendar, [] { return true; })
            && !edited.plan(thread, *edit_frame, {}, original, area)
            && !edited.plan(thread, *skipped, {}, original, area),
            "duplicate or superseded frame was allowed to apply the pending profile");
    const auto later_plan = edited.plan(thread, *latest, {}, original, area);
    require(later_plan && later_plan->world.calendar && later_plan->world.calendar->day
            && later_plan->world.calendar->day->number == 4,
            "the latest frame did not apply the confirmed day-driven profile");
    const auto repeated = frame(edited, edited_native, true, nullptr, nullptr, true);
    require(repeated && edited.queue_calendar_settings(*profiles.fixed),
            "fixture could not queue a later confirmed edit");
    const auto repeated_plan = edited.plan(thread, *repeated, {}, original, area);
    require(repeated_plan && repeated_plan->world.calendar
        && repeated_plan->world.calendar->season == *profiles.fixed->fixed_season
        && !repeated_plan->world.calendar->day, "an unchanged saved revision overrode a later edit");

    FieldObserverCallbacks unconfigured(std::nullopt, 0x140000000, thread, {}, build);
    SessionFieldFixture unconfigured_native(build);
    const auto profile_frame = frame(unconfigured, unconfigured_native, true);
    require(profile_frame && unconfigured.queue_calendar_settings(*profiles.fixed)
            && unconfigured.plan(thread, *profile_frame, {}, original, area),
            "a qualified frame could not apply the first confirmed profile");

    edited.report_loss();
    require(!edited.queue_calendar_settings(*profiles.calendar),
            "a lost field callback accepted a settings edit");

    FieldObserverCallbacks with_water(profiles.fixed, 0x140000000, thread, {}, build);
    SessionFieldFixture water_native(build);
    const auto water_frame = frame(with_water, water_native, true);
    require(water_frame.has_value(), "water fixture did not capture an owner frame");
    const auto& frame_identity = water_frame->frame();
    const auto field_identity = frame_identity.selection.selection.identity;
    const AuthoredWaterIdentity river{WaterArchiveRoot::base, "leveldata/hda/hda_000000000000000001.pami", {1}};
    const AuthoredWaterIdentity sea{WaterArchiveRoot::base, "leveldata/hda/hda_000000000000000002.pami", {2}};
    const LocatedWaterSite water_sites[]{
        {WaterKind::river, -10141, -4437, RegionClimate::temperate, 0, 0, 0, {},
         WaterSourceBinding{river, river, field_identity}},
        {WaterKind::sea, -10140, -4437, RegionClimate::temperate, 0, 0, 0, {},
         WaterSourceBinding{sea, sea, field_identity}},
    };
    const WaterContact river_mouth[]{{0, 1}};
    const std::optional<std::size_t> feeds[]{0u, 1u, std::nullopt};
    const CopiedFieldWater water{with_water.lifetime(), frame_identity.selection,
                                frame_identity.sequence, water_sites, river_mouth, feeds};
    const WaterSettings solid_water{IceCover::solid, 1};
    auto mismatched_water = water;
    mismatched_water.observer_lifetime = replacement.lifetime();
    require(!with_water.plan(thread, *water_frame, solid_water, original, area, mismatched_water),
            "accepted water from another observer lifetime");
    mismatched_water = water;
    mismatched_water.selection.selection.identity.generation++;
    require(!with_water.plan(thread, *water_frame, solid_water, original, area, mismatched_water),
            "accepted water from another field selection");
    mismatched_water = water;
    mismatched_water.sequence++;
    require(!with_water.plan(thread, *water_frame, solid_water, original, area, mismatched_water),
            "accepted water copied for another frame sequence");

    const auto water_plan = with_water.plan(thread, *water_frame, solid_water, original, area, water);
    require(water_plan && water_plan->climate
            && water_plan->world.water == std::vector<std::optional<WaterTarget>>{
                WaterTarget{IceCover::solid, 1}, WaterTarget{IceCover::open, 0}}
            && water_plan->world.curtains == std::vector<std::optional<CurtainCover>>{
                CurtainCover::frozen, CurtainCover::flowing, std::nullopt},
            "owner frame did not plan climate, inland water, sea and curtains together");

    if (profiles.startup_water) {
        FieldObserverCallbacks started_water(profiles.fixed, 0x140000000, thread, profiles.startup_water, build);
        SessionFieldFixture started_native(build);
        const auto started_frame = frame(started_water, started_native, true);
        require(started_frame && started_frame->frame().selection == water.selection,
                "could not capture the startup preference fixture");
        auto started_snapshot = water;
        started_snapshot.observer_lifetime = started_water.lifetime();
        started_snapshot.sequence = started_frame->frame().sequence;
        const auto started = started_water.plan(thread, *started_frame, solid_water, original, area, started_snapshot);
        require(started && started->world.water == std::vector<std::optional<WaterTarget>>{
                    WaterTarget{IceCover::thin, 0.5}, WaterTarget{IceCover::open, 0.0}}
                && started->world.curtains[0] == CurtainCover::flowing,
                "startup preference did not reach the first qualified field plan");
    }

    const auto preferences = read_water_profile("[pywel-water-v1]\nice=thick\nheight=-1.25\n");
    bool queued_water = false;
    {
        std::jthread menu_thread([&] {
            queued_water = preferences && with_water.queue_water_preferences({IceCover::thin, 2.0})
                && with_water.queue_water_preferences(*preferences)
                && !with_water.queue_water_preferences({IceCover::solid, 3.1})
                && !with_water.queue_water_preferences({static_cast<IceCover>(99), 0.0});
        });
    }
    require(queued_water && !with_water.plan(thread, *water_frame, solid_water, original, area, water),
            "duplicate frame or invalid preferences accepted");
    const auto current = frame(with_water, water_native, true, nullptr, nullptr, true);
    require(current && current->frame().selection == frame_identity.selection,
            "could not capture a second frame with matching water ownership");
    auto current_water = water;
    current_water.sequence = current->frame().sequence;
    require(!with_water.plan(thread + 1, *current, solid_water, original, area, current_water),
            "foreign thread could plan the pending preferences");
    const auto preferred = with_water.plan(thread, *current, solid_water, original, area, current_water);
    require(preferred && preferred->world.water == std::vector<std::optional<WaterTarget>>{
                WaterTarget{IceCover::thick, -1.25}, WaterTarget{IceCover::open, 0}}
            && preferred->world.curtains[0] == CurtainCover::frozen,
            "owner did not apply the latest profile to inland water while preserving the sea");

    const auto later = frame(with_water, water_native, true, nullptr, nullptr, true);
    require(later.has_value(), "could not observe a later owner frame");
    current_water.sequence = later->frame().sequence;
    const auto persistent = with_water.plan(thread, *later, solid_water, original, area, current_water);
    require(persistent && persistent->world.water == preferred->world.water,
            "confirmed preferences did not persist into a later frame");

    const auto authored = frame(with_water, water_native, true, nullptr, nullptr, true);
    require(authored && with_water.queue_water_preferences({IceCover::open, {}}),
            "could not confirm Off and authored height");
    current_water.sequence = authored->frame().sequence;
    const auto open = with_water.plan(thread, *authored, solid_water, original, area, current_water);
    require(open && open->world.water[0] == WaterTarget{IceCover::open, 0.0}
            && open->world.curtains[0] == CurtainCover::flowing,
            "authored height or explicit Off left the previous frozen target active");
    with_water.close();
    require(!with_water.queue_water_preferences(*preferences), "closed callback accepted a water profile");

    FieldObserverCallbacks closing(profiles.calendar, 0x140000000, thread, {}, build);
    SessionFieldFixture closing_native(build);
    struct BlockedReturn {
        SessionFieldFixture& native;
        std::binary_semaphore entered{0};
        std::binary_semaphore proceed{0};
        bool waiting = true;
    } blocked{closing_native};
    const auto block = [](void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept {
        auto& state = *static_cast<BlockedReturn*>(context);
        if (std::exchange(state.waiting, false)) {
            state.entered.release();
            state.proceed.acquire();
        }
        return state.native.read(&state.native, address, bytes);
    };
    std::optional<CallbackSeasonFrame> after_close;
    std::exception_ptr worker_error;
    std::jthread worker([&] {
        try {
            after_close = frame(closing, closing_native, true, block, &blocked);
        } catch (...) {
            worker_error = std::current_exception();
            if (blocked.waiting) {
                blocked.entered.release();
            }
        }
    });
    const bool entered = blocked.entered.try_acquire_for(std::chrono::seconds(5));
    closing.close();
    const bool held_while_active = !closing.can_reclaim(true);
    const auto late = closing.observe(thread, foreign, count_reads, &ignored_reads);
    blocked.proceed.release();
    worker.join();
    if (worker_error) {
        std::rethrow_exception(worker_error);
    }
    require(entered && !blocked.waiting && held_while_active && !late && ignored_reads == 0
            && !after_close && !closing.can_reclaim(false) && closing.can_reclaim(true),
            "closing an in-flight callback admitted stale work or allowed early reclamation");
}

void verify_shared_field_plan(std::span<const std::uint8_t> baseline, const ReplaySettings& profiles)
{
    constexpr ClimateTexelRect area{125, 307, 134, 316};
    const auto pixels = baseline.subspan(128);
    const ClimateTextureLifetime texture{0x140000, 0x150000, 0x160000, 12};
    const OwnedClimateUpload upload{texture, {
        "0002/texture/climate_texture_1.dds", ClimateUploadFormat::rgba8,
        climate_side, climate_side, 1, 0, 0, climate_side * 4, pixels
    }};
    const auto original = OriginalClimateMap::admit(texture, baseline, upload);
    require(original.has_value(), "failed to retain the original climate");
    auto other_texture = texture;
    other_texture.generation++;
    require(!OriginalClimateMap::admit(other_texture, baseline, upload),
            "accepted baseline pixels attributed to another texture lifetime");

    require(profiles.calendar && profiles.fixed && !profiles.refused, "profile fixtures had unexpected results");
    for (const auto field_build : {NativeFieldClockBuild::retained, NativeFieldClockBuild::steam_26776744}) {
        verify_ordered_field_stream(*original, area, profiles, field_build);
        verify_field_capture_ingress(*original, area, profiles, field_build);
    }
#ifdef _WIN32
    verify_windows_field_context();
#endif
    SeasonSession session(profiles.calendar);
    SessionFieldFixture native;
    const auto selecting = native.snapshot(4, 9);
    const auto selection = session.select_field(selecting, native.select);
    require(selection.has_value(), "shared planner fixture did not select a routed field");
    const auto identity = selection->selection.identity;
    const auto terminal = native.snapshot(4, 0x18);
    std::array<std::uint8_t, native_field_time_bytes> time{};
    time[0] = 64;
    const CopiedSeasonClock clock{native.clock, native.copy.time_producer.address, *selection, time};
    const AuthoredWaterIdentity nas{
        WaterArchiveRoot::base, "leveldata/hda/hda_55a3878b7a6f005440.pami",
        {0x8b, 0x87, 0xa3, 0x55, 0x54, 0x00, 0x6f, 0x7a, 0x04, 0, 0, 0, 0, 0, 0, 0}
    };
    const std::array water{LocatedWaterSite{WaterKind::river, -10141, -4437,
        RegionClimate::temperate, -1, -8, 6, std::nullopt, WaterSourceBinding{nas, nas, identity}}};
    const std::optional<std::size_t> feeds[]{0};
    CopiedSeasonFrame frame{terminal, terminal, *selection, 1, clock, water, {}, feeds};
    require(!session.plan(frame, {}, *original, area), "planner ran before ordinary field completion");
    require(session.complete_field(terminal, native.complete, *selection, 0x17),
            "ordinary completion did not admit the selected field");
    const auto winter = session.plan(frame, {}, *original, area);
    require(winter && winter->climate && winter->world.calendar
            && winter->world.calendar->temperature_shift_c == winter->climate->shift_c
            && winter->climate->field == identity && winter->climate->texture == texture
            && winter->world.water[0] == WaterTarget{IceCover::thick, 0}
            && winter->world.curtains[0] == CurtainCover::frozen,
            "climate and water did not share the qualified winter reading");

    const auto prepared = session.prepare_climate(*winter->climate, *original);
    require(prepared && prepared->request() == *winter->climate
            && session.revalidate_climate(*prepared, terminal, texture),
            "the prepared climate did not retain its request through publication preflight");
    require(!session.revalidate_climate(*prepared, terminal, other_texture)
            && !session.revalidate_climate(*prepared, terminal, std::nullopt),
            "a replacement or missing texture passed climate publication preflight");
    const auto changed_high = sample_climate_day_high(prepared->transfer().cpu_words, -10141, -4437);
    require(changed_high && *changed_high > 1.36f && *changed_high < 1.37f,
            "prepared winter field did not change the climate map");

    const auto stale_frame = frame;
    time[0] = 65;
    require(frame.clock->record[0] == 64, "the queued frame borrowed its source clock");
    frame.clock->record = time;
    ++frame.sequence;
    const auto repeated = session.plan(frame, {}, *original, area);
    require(repeated && repeated->climate == winter->climate && repeated->world.calendar
            && repeated->world.calendar->day && repeated->world.calendar->day->number == 5
            && repeated->world.water[0] == WaterTarget{IceCover::thick, 0},
            "a repeated day changed the payload or applied the shift to water twice");
    require(!session.prepare_climate(*winter->climate, *original, winter->climate),
            "an available unchanged payload was prepared again");
    require(session.prepare_climate(*winter->climate, *original).has_value(),
            "a missing payload could not retry");

    time[0] = 124;
    frame.clock->record = time;
    ++frame.sequence;
    const auto newer = session.plan(frame, {}, *original, area);
    require(newer && newer->climate && newer->climate != winter->climate
            && newer->world.calendar && newer->world.calendar->season == Season::summer
            && newer->world.water[0] == WaterTarget{IceCover::open, 0}
            && newer->world.curtains[0] == CurtainCover::flowing,
            "the next summer did not replace both winter decisions");
    require(!session.prepare_climate(*winter->climate, *original)
            && !session.revalidate_climate(*prepared, terminal, texture),
            "a superseded climate request prepared or retained its old payload");
    require(!session.plan(stale_frame, {}, *original, area)
            && !session.plan(frame, {}, *original, area),
            "late or duplicate frame from the same selection replaced the summer plan");
    const auto summer_payload = session.prepare_climate(*newer->climate, *original, winter->climate);
    require(summer_payload && session.revalidate_climate(*summer_payload, terminal, texture),
            "a new climate request reused the wrong available payload");

    CalendarSettings invalid = *profiles.calendar;
    invalid.season_days.fill(0);
    require(!session.update_calendar_settings(invalid)
            && session.update_calendar_settings(*profiles.calendar)
            && session.revalidate_climate(*summer_payload, terminal, texture),
            "invalid or unchanged settings invalidated current climate work");
    require(session.update_calendar_settings(*profiles.fixed)
            && !session.revalidate_climate(*summer_payload, terminal, texture)
            && !session.prepare_climate(*newer->climate, *original)
            && !session.plan(frame, {}, *original, area),
            "fixed season edit allowed old work or a duplicate frame");
    ++frame.sequence;
    const auto edited = session.plan(frame, {}, *original, area);
    require(edited && edited->field == identity && edited->climate && edited->world.calendar
            && edited->world.calendar->season == Season::winter && !edited->world.calendar->day
            && edited->world.water[0] == WaterTarget{IceCover::thick, 0}
            && edited->world.curtains[0] == CurtainCover::frozen,
            "fixed Winter did not change both decisions within the same field");
    require(session.update_calendar_settings(*profiles.calendar), "calendar mode could not be restored");

    auto changed = *newer->climate;
    changed.field.generation++;
    require(!session.prepare_climate(changed, *original), "a different field could prepare the request");
    changed = *newer->climate;
    changed.texture.generation++;
    require(!prepare_pending_field_climate(changed, changed, *original),
            "a new texture lifetime reused old original pixels");

    frame.clock->site.write_rva = 0x22a9c07;
    ++frame.sequence;
    const auto fixed_ice = session.plan(frame, {IceCover::open, 0}, *original, area);
    require(fixed_ice && fixed_ice->field == identity && !fixed_ice->climate
            && fixed_ice->world.water[0] == WaterTarget{IceCover::open, 0},
            "unavailable calendar blocked an independent fixed water request");
    require(!session.prepare_climate(*newer->climate, *original)
            && !session.revalidate_climate(*summer_payload, terminal, texture),
            "work survived the loss of the current climate request");

    frame.clock = CopiedSeasonClock{native.clock, native.copy.time_producer.address, *selection, time};
    ++frame.sequence;
    const auto resumed = session.plan(frame, {}, *original, area);
    require(resumed && resumed->climate == newer->climate, "qualified clock could not restore the request");
    const auto cleared = native.snapshot(0xffff, 8, identity.index);
    session.clear_field(cleared, native.clear, *selection);
    require(!session.prepare_climate(*newer->climate, *original),
            "cleared field could prepare without a new frame");
    const auto next = session.select_field(selecting, native.select);
    require(next && next->selection.identity != identity
            && !session.complete_field(terminal, native.complete, *selection, 0x17)
            && session.complete_field(terminal, native.complete, *next, 0x17),
            "reused index was not bound to fresh routed completion");
    auto next_water = water;
    next_water.front().source->registered_field = next->selection.identity;
    CopiedSeasonFrame next_frame{terminal, terminal, *next, 1, frame.clock, next_water, {}, feeds};
    require(!session.plan(next_frame, {}, *original, area), "the retired field's clock entered the current plan");
    next_frame.clock->selection = *next;
    ++next_frame.sequence;
    const auto reloaded = session.plan(next_frame, {}, *original, area);
    require(reloaded && reloaded->climate && reloaded->field == next->selection.identity
            && reloaded->world.water[0] == WaterTarget{IceCover::open, 0},
            "reused field did not produce its own climate and water plan");
    session.clear_field(cleared, native.clear, *selection);
    const auto reloaded_payload = session.prepare_climate(*reloaded->climate, *original);
    require(!session.plan(frame, {}, *original, area) && !session.prepare_climate(*newer->climate, *original)
            && !session.revalidate_climate(*summer_payload, terminal, texture)
            && reloaded_payload && session.revalidate_climate(*reloaded_payload, terminal, texture),
            "retired field payload passed or a stale clear displaced the new field's work");

    // Current copies are authoritative. Queued observations cannot retire a newer field.
    const auto owner_address = native.copy.frame_owner.address;
    native.copy.frame_owner.address += 8;
    const auto replaced = native.snapshot(4, 0x18);
    auto mixed = next_frame;
    mixed.after = replaced;
    ++mixed.sequence;
    require(!session.plan(mixed, {}, *original, area)
            && session.prepare_climate(*reloaded->climate, *original).has_value(),
            "mismatched queued frame retired the current route");
    require(!session.revalidate_climate(*reloaded_payload, replaced, texture)
            && !session.prepare_climate(*reloaded->climate, *original) && !session.plan(next_frame, {}, *original, area),
            "replaced owner left a climate or water plan eligible");

    native.copy.frame_owner.address = owner_address;
    const auto restored = session.select_field(selecting, native.select);
    require(restored && session.complete_field(terminal, native.complete, *restored, 0x17),
            "restored route did not require a fresh selection");
    next_water.front().source->registered_field = restored->selection.identity;
    next_frame.selection = *restored;
    next_frame.sequence = 1;
    next_frame.clock->selection = *restored;
    const auto restored_plan = session.plan(next_frame, {}, *original, area);
    require(restored_plan && restored_plan->climate, "restored route did not generate a fresh request");
    put(native.producer, 0x20, native.copy.wrapper.address + 8);
    const auto lost = ClientFieldFrame::admit(native.copy);
    require(!lost, "broken current wrapper still admitted");
    session.observe_current_field(lost);
    require(!session.prepare_climate(*restored_plan->climate, *original), "lost route left climate work eligible");
    session.observe_current_field(terminal);
    require(!session.plan(next_frame, {}, *original, area)
            && !session.complete_field(terminal, native.complete, *restored, 0x17),
            "returning route revived a retired generation without selection");

    for (const auto* settings : {&profiles.fixed, &profiles.refused}) {
        SeasonSession restarted(*settings);
        put(native.producer, 0x20, native.copy.wrapper.address);
        const auto fresh = restarted.select_field(native.snapshot(5, 9), native.select);
        const auto phase = native.snapshot(5, 0x18);
        require(fresh && restarted.complete_field(phase, native.complete, *fresh, 0x17),
                "startup profile replay did not establish a field");
        auto fresh_water = water;
        fresh_water.front().source->registered_field = fresh->selection.identity;
        const CopiedSeasonFrame no_time{phase, phase, *fresh, 1, std::nullopt, fresh_water, {}, feeds};
        const auto result = restarted.plan(no_time, {IceCover::thick, 0}, *original, area);
        if (*settings) {
            require(result && result->climate && result->world.calendar
                    && result->world.calendar->season == Season::winter && !result->world.calendar->day
                    && result->world.water[0] == WaterTarget{IceCover::thick, 0},
                    "fixed startup season did not work without a registered day");
        } else {
            require(!result, "refused profile allowed planning even with a completed field");
        }
    }
}

void verify(std::span<const std::uint32_t> climate)
{
    const auto bank = sample_climate_day_high(climate, -10141.0f, -4437.0f);
    require(bank && *bank > 25.28f && *bank < 25.29f, "wrong native Nas River input");

    const NativeFieldIdentity identity{8, 0};
    const AuthoredWaterIdentity nas{
        WaterArchiveRoot::base, "leveldata/hda/hda_55a3878b7a6f005440.pami",
        {0x8b, 0x87, 0xa3, 0x55, 0x54, 0x00, 0x6f, 0x7a, 0x04, 0, 0, 0, 0, 0, 0, 0}
    };
    WaterSourceFixture source_fixture(nas);
    source_fixture.verify_scene_lifetime();
    source_fixture.verify_selector_provider();
    const auto decoded_source = decode_native_water_source(source_fixture.copy);
    require(decoded_source && decoded_source->scene_uuid == nas.scene_uuid
            && decoded_source->pami_path == nas.pami_path, "failed to decode the known Nas River source");
    source_fixture.verify_refusals();
    source_fixture.verify_stream_removal();
    const auto rooted = verify_pami_delivery(nas, source_fixture);
    const LocatedWaterSite river{WaterKind::river, -10141.0f, -4437.0f,
                                 RegionClimate::temperate, -1.0f, -8.0f, 6.0f, std::nullopt,
                                 WaterSourceBinding{nas, rooted, identity}};
    auto sites = std::array{river, river, river, river};
    sites[1].source->authored.scene_uuid[0]++;
    sites[1].source->registered = sites[1].source->authored;
    sites[2].kind = WaterKind::sea;
    sites[2].source->authored.pami_path = "leveldata/hda/hda_77b21e715f6d007020.pami";
    sites[2].source->authored.scene_uuid[0]--;
    sites[2].source->registered = sites[2].source->authored;
    sites[3].source->authored.scene_uuid[1]++;
    sites[3].source->registered = sites[3].source->authored;
    sites[3].world_x = std::numeric_limits<float>::infinity();
    const WaterContact contacts[]{{0, 1}, {1, 2}};
    const std::optional<std::size_t> feeds[]{0u, 1u, 2u, 3u, std::nullopt};
    std::array<std::uint8_t, native_field_time_bytes> field_time{};
    field_time[0] = 64;
    const NativeFieldState terminal{identity, 0x18};
    const NativeFieldCapture capture{terminal, terminal, identity, field_time};
    SeasonWorldSnapshot snapshot{capture, climate, sites, contacts, feeds};
    const CalendarSettings calendar;
    auto plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->calendar && plan->calendar->season == Season::winter && plan->calendar->day &&
            plan->calendar->day->number == 4, "world tick did not select settled winter");
    require(plan->water == std::vector<std::optional<WaterTarget>>{
                WaterTarget{IceCover::thick, 0}, WaterTarget{IceCover::thick, 0},
                WaterTarget{IceCover::open, 0}, std::nullopt},
            "river and sea did not keep distinct requests");
    require(plan->curtains == std::vector<std::optional<CurtainCover>>{
                CurtainCover::frozen, CurtainCover::frozen, CurtainCover::flowing, std::nullopt, std::nullopt},
            "upstream cover, sea feed, or unresolved feed did not propagate correctly");

    const auto require_preserved = [&](const char* message) {
        const auto unresolved = evaluate_season_world(calendar, snapshot);
        require(unresolved && !unresolved->water[0] && !unresolved->curtains[0]
                && unresolved->water[1] == WaterTarget{IceCover::thick, 0}
                && unresolved->curtains[1] == CurtainCover::frozen, message);
    };
    sites[0].source.reset();
    require_preserved("water with missing registration changed state");
    sites[0] = river;
    sites[0].source->registered_field.generation--;
    require_preserved("stale registration changed water");
    sites[0] = river;
    sites[0].source->registered.scene_uuid[0]++;
    require_preserved("another placement of the same PAMI changed water");
    sites[0] = river;
    sites[0].source->authored.scene_uuid = {};
    sites[0].source->registered.scene_uuid = {};
    require_preserved("matching empty scene UUIDs changed water");
    sites[0] = river;
    sites[0].source->registered.pami_path = sites[2].source->registered.pami_path;
    require_preserved("another PAMI changed water");
    sites[0] = river;
    sites[2].source->registered.root = WaterArchiveRoot::dlc_01;
    const auto mismatched_sea = evaluate_season_world(calendar, snapshot);
    require(mismatched_sea && !mismatched_sea->water[2] && !mismatched_sea->curtains[2]
            && mismatched_sea->water[0] == WaterTarget{IceCover::thick, 0}, "same PAMI path from another archive root matched");
    sites[2].source->registered = sites[2].source->authored;

    sites[0].cold_wave_c = -1.0f;
    sites[1].cold_wave_c = -1.0f;
    plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->water[0] == WaterTarget{IceCover::thin, 0} && plan->curtains[0] == CurtainCover::flowing,
            "thin river should leave the curtain flowing");
    field_time[0] = 91;
    plan = evaluate_season_world(calendar, snapshot);
    require(plan && plan->calendar && plan->calendar->season == Season::spring && plan->water[0] == WaterTarget{IceCover::open, 0} &&
            plan->curtains[0] == CurtainCover::flowing, "spring did not thaw the river and curtains");

    snapshot.field.registered_time = {};
    require(!evaluate_season_world(calendar, snapshot), "day mode admitted an unavailable clock");
    auto fixed = calendar;
    fixed.fixed_season = Season::winter;
    require(evaluate_season_world(fixed, snapshot).has_value(), "fixed winter incorrectly needs a clock");
    field_time[0] = 1;
    field_time[4] = 12;
    field_time[22] = 12;
    snapshot.field = capture;
    snapshot.field.normal_completion.reset();
    require(!evaluate_season_world(calendar, snapshot) && !evaluate_season_world(fixed, snapshot),
            "terminal phase without ordinary completion admitted the field");

    snapshot.field = capture;
    snapshot.field.before.transition_phase = 0x17;
    require(!evaluate_season_world(calendar, snapshot), "admitted a capture started during a transition");
    snapshot.field = capture;
    snapshot.field.after.transition_phase = 0x01;
    require(!evaluate_season_world(calendar, snapshot), "admitted a capture ended during a transition");
    snapshot.field = capture;
    snapshot.field.after.identity.generation++;
    require(!evaluate_season_world(calendar, snapshot), "admitted a reused index from a different lifetime");
    snapshot.field = capture;
    snapshot.field.normal_completion->index++;
    require(!evaluate_season_world(calendar, snapshot), "admitted completion for another index");
    snapshot.field = capture;
    snapshot.field.normal_completion->generation++;
    require(!evaluate_season_world(calendar, snapshot), "admitted completion from another lifetime");
    const NativeFieldIdentity unselected{8, 0xffff};
    snapshot.field = {{unselected, 0x18}, {unselected, 0x18}, unselected, field_time};
    require(!evaluate_season_world(calendar, snapshot), "admitted an unselected field");
    const NativeFieldIdentity unassigned{0, 0};
    snapshot.field = {{unassigned, 0x18}, {unassigned, 0x18}, unassigned, field_time};
    require(!evaluate_season_world(calendar, snapshot), "admitted a field without a lifetime identity");

    snapshot.field = capture;
    const auto day_one = evaluate_season_world(calendar, snapshot);
    require(day_one && day_one->calendar && day_one->calendar->season == Season::summer && day_one->calendar->day &&
            day_one->calendar->day->number == 1, "loaded field refused a legitimate day one");

    snapshot.field.registered_time = {};
    snapshot.baseline_climate = {};
    const WaterSettings solid{IceCover::solid, 3.0};
    const auto solid_plan = evaluate_season_world(calendar, snapshot, solid);
    require(solid_plan && !solid_plan->calendar
            && solid_plan->water[0] == WaterTarget{IceCover::solid, 3.0}
            && solid_plan->water[2] == WaterTarget{IceCover::open, 0}
            && solid_plan->curtains[0] == CurtainCover::frozen,
            "fixed solid must work without weather, keeping the sea at native level");

    const auto thin_plan = evaluate_season_world(calendar, snapshot, {IceCover::thin, -3.0});
    require(thin_plan && thin_plan->water[0] == WaterTarget{IceCover::thin, -3.0}
            && thin_plan->curtains[0] == CurtainCover::flowing,
            "fixed thin cover should preserve curtain flow");

    const auto off_plan = evaluate_season_world(calendar, snapshot, {IceCover::open, 0});
    require(off_plan && off_plan->water[0] == WaterTarget{IceCover::open, 0}
            && off_plan->curtains[0] == CurtainCover::flowing,
            "fixed off must request native height and liquid water");

    const ThawOpening circle{-10141, -4437, 2};
    // Synthetic, independently supplied shoreline bounds for this fixture.
    const WaterFootprintPoint authored_cell[]{
        {-10145, -4441}, {-10137, -4441}, {-10137, -4433}, {-10145, -4433}};
    const WaterFootprintPoint registered_cell[]{
        {-10144, -4440}, {-10144, -4434}, {-10138, -4434}, {-10138, -4440}};
    const WaterFootprint authored{nas, solid.fixed_level_offset, authored_cell};
    const RegisteredWaterFootprint registered{{rooted, solid.fixed_level_offset, registered_cell}, identity};
    WaterSettings marked = solid;
    marked.thaw_opening = MarkedThawOpening::qualify(authored, registered, circle);
    require(marked.thaw_opening.has_value(), "refused an opening contained by both shoreline bounds");

    require(!MarkedThawOpening::qualify(authored, registered, {-10143, -4437, 2}),
            "accepted an opening with its center inside but radius crossing the native shoreline");
    require(!MarkedThawOpening::qualify(authored, registered, {-10141, -4437, 3}),
            "accepted an opening tangent to the native shoreline");
    require(!MarkedThawOpening::qualify(registered.cell, {authored, identity}, {-10143, -4437, 2}),
            "accepted a circle that exceeded the authored shoreline");

    auto other = registered;
    other.cell.body.scene_uuid[0]++;
    require(!MarkedThawOpening::qualify(authored, other, circle), "accepted a different registration");
    other = registered;
    other.cell.level_offset = 0;
    require(!MarkedThawOpening::qualify(authored, other, circle), "accepted geometry for a different height");

    const WaterFootprintPoint crossed[]{
        {-10144, -4440}, {-10138, -4434}, {-10138, -4440}, {-10144, -4434}};
    const WaterFootprintPoint concave[]{
        {-10146, -4442}, {-10136, -4442}, {-10136, -4432}, {-10141, -4434}, {-10146, -4432}};
    const WaterFootprintPoint repeated[]{
        {-10144, -4440}, {-10144, -4434}, {-10138, -4434}, {-10138, -4440}, {-10144, -4440}};
    for (const auto boundary : {std::span<const WaterFootprintPoint>{crossed},
                                std::span<const WaterFootprintPoint>{concave},
                                std::span<const WaterFootprintPoint>{repeated},
                                std::span<const WaterFootprintPoint>{}}) {
        other = registered;
        other.cell.boundary = boundary;
        require(!MarkedThawOpening::qualify(authored, other, circle), "accepted an invalid convex cell");
    }
    const auto marked_plan = evaluate_season_world(calendar, snapshot, marked);
    require(marked_plan && marked_plan->water[0] == WaterTarget{IceCover::solid, 3.0, circle}
            && marked_plan->water[1] == solid_plan->water[1] && marked_plan->water[2] == solid_plan->water[2]
            && marked_plan->curtains == solid_plan->curtains,
            "marked opening spilled into another placement, sea water or its curtain");

    verify_thaw_boundary(identity, nas);
    const WaterChangeRequest marked_request{identity, nas, 8, *marked_plan->water[0]};
    const auto boundary = ThawOpeningBoundary::prepare(*marked.thaw_opening, marked_request);
    require(boundary.has_value(), "qualified raised opening could not prepare geometry");
    auto marked_parts = prepared_parts(marked_request);
    marked_parts.surface_boundary = std::make_shared<const ThawOpeningBoundary>(*boundary);
    marked_parts.collision_boundary = marked_parts.surface_boundary;
    require(all_water_parts_prepared(marked_request, marked_parts), "matching opening companions were refused");
    marked_parts.collision->target.opening.reset();
    require(!all_water_parts_prepared(marked_request, marked_parts), "solid collision was accepted for an open patch");

    auto stale = marked;
    other = registered;
    ++other.field.generation;
    stale.thaw_opening = MarkedThawOpening::qualify(authored, other, circle);
    require(stale.thaw_opening.has_value(), "refused the otherwise valid next-generation footprint");
    const auto stale_plan = evaluate_season_world(calendar, snapshot, stale);
    require(stale_plan && stale_plan->water == solid_plan->water, "a mark crossed field lifetimes");

    auto ocean = marked;
    auto ocean_authored = authored;
    ocean_authored.body = sites[2].source->authored;
    other = registered;
    other.cell.body = sites[2].source->registered;
    ocean.thaw_opening = MarkedThawOpening::qualify(ocean_authored, other, circle);
    require(ocean.thaw_opening.has_value(), "refused the otherwise valid sea footprint");
    const auto ocean_plan = evaluate_season_world(calendar, snapshot, ocean);
    require(ocean_plan && ocean_plan->water == solid_plan->water, "a mark changed sea water");

    auto invalid_circle = circle;
    invalid_circle.radius = std::numeric_limits<double>::infinity();
    require(!MarkedThawOpening::qualify(authored, registered, invalid_circle), "accepted a nonfinite opening radius");

    auto raised = marked;
    raised.fixed_level_offset = 1;
    const auto raised_plan = evaluate_season_world(calendar, snapshot, raised);
    require(raised_plan && raised_plan->water[0] == WaterTarget{IceCover::solid, 1},
            "an opening persisted at a different height without a matching footprint");

    auto thin_mark = marked;
    thin_mark.fixed_ice = IceCover::thin;
    const auto thin_mark_plan = evaluate_season_world(calendar, snapshot, thin_mark);
    require(thin_mark_plan && thin_mark_plan->water[0] == WaterTarget{IceCover::thin, 3.0},
            "thin ice was treated as walkable ice for a local opening");

    const auto neighboring_source = sites[1].source;
    sites[1].source = sites[0].source;
    const auto ambiguous_mark = evaluate_season_world(calendar, snapshot, marked);
    require(ambiguous_mark && ambiguous_mark->water == solid_plan->water, "an ambiguous mark opened two placements");
    sites[1].source = neighboring_source;

    sites[0].source.reset();
    const auto unknown_plan = evaluate_season_world(calendar, snapshot, solid);
    require(unknown_plan && !unknown_plan->water[0] && !unknown_plan->curtains[0],
            "fixed ice changed an unqualified body");
    sites[0] = river;
    require(!evaluate_season_world(calendar, snapshot, {IceCover::thick, 3.01}),
            "accepted an out of range offset");
    require(!evaluate_season_world(calendar, snapshot, {IceCover::thick, std::numeric_limits<double>::quiet_NaN()}),
            "accepted a nonfinite offset");

    const WaterChangeRequest request{identity, nas, 7, *solid_plan->water[0]};
    const PreparedWaterParts ready{request, request, request, request, request, request};
    require(all_water_parts_prepared(request, ready), "refused fully prepared matching water parts");
    auto partial = ready;
    partial.fluid.reset();
    require(!all_water_parts_prepared(request, partial), "accepted a surface change without fluid readiness");
    partial = ready;
    partial.collision->target.ice = IceCover::open;
    require(!all_water_parts_prepared(request, partial), "accepted liquid collision for refrozen water");
    partial = ready;
    partial.queries->target.level_offset = 0;
    require(!all_water_parts_prepared(request, partial), "accepted a raised surface with a native-height query");
    partial = ready;
    partial.navigation->field.generation--;
    require(!all_water_parts_prepared(request, partial), "accepted a companion from another field lifetime");
    partial = ready;
    partial.effects->revision--;
    require(!all_water_parts_prepared(request, partial), "accepted an older request with the same state");
    partial = ready;
    partial.fluid->body.scene_uuid[0]++;
    require(!all_water_parts_prepared(request, partial), "accepted another placement using the same asset");

    snapshot.field = capture;
    require(!evaluate_season_world(fixed, snapshot), "world plan used an unavailable climate map");
    snapshot.baseline_climate = climate;
    const WaterContact invalid_contact[]{{0, sites.size()}};
    snapshot.contacts = invalid_contact;
    require(!evaluate_season_world(fixed, snapshot), "world plan accepted an invalid water contact");
    snapshot.contacts = contacts;
    const std::optional<std::size_t> invalid_feed[]{sites.size()};
    snapshot.upstream_feeds = invalid_feed;
    require(!evaluate_season_world(fixed, snapshot), "world plan accepted an invalid curtain feed");
    verify_water_level_reach(capture, nas);
    verify_water_level_publication(capture, nas);
}

}  // namespace

int main(int argc, char** argv)
try {
#ifdef _WIN32
    if (argc != 2 && argc != 4) {
        std::cerr << "Usage: test-season-world <native climate fixture DDS> [game image profile directory]\n";
        return 2;
    }
    const auto profiles = argc == 4 ? replay_settings(argv[2], argv[3]) : replay_settings();
#else
    if (argc != 2) {
        std::cerr << "Usage: test-season-world <native climate fixture DDS>\n";
        return 2;
    }
    const auto profiles = replay_settings();
#endif
    const auto baseline = load_baseline(argv[1]);
    const auto grid = pywel::decode_climate_grid(baseline);
    require(grid.has_value(), "invalid climate fixture");
    verify(*grid);
    verify_native_water_correction_gate();
    verify_native_actor_physics_mode_write();
    verify_native_actor_swimability_cache();
    verify_native_player_water_state_write();
    verify_native_navigation_tile();
    verify_native_navigation_cache_refresh();
    verify_seasonal_climate(baseline);
    verify_shared_field_plan(baseline, profiles);
    std::cout << "Verified shared seasonal field planning, climate, water-part, reach, publication, source, and completed fallback checks "
                 "using the native Nas River climate fixture\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
