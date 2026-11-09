#include "field_gateway_windows.hpp"

#include <algorithm>
#include <cstring>

extern "C" {
extern const std::uint8_t field_gateway_template_begin[];
extern const std::uint8_t field_gateway_flags_begin[];
extern const std::uint8_t field_gateway_template_end[];
extern const std::uint8_t field_gateway_site_value[];
extern const std::uint8_t field_gateway_callback_value[];
extern const std::uint8_t field_gateway_context_value[];
}

namespace pywel {
namespace {

std::uintptr_t template_offset(const std::uint8_t* label) noexcept
{
    return reinterpret_cast<std::uintptr_t>(label)
        - reinterpret_cast<std::uintptr_t>(field_gateway_template_begin);
}

// Version 1, no handler. The main range has an eight-byte flags slot
// and a 0x2c0-byte stack allocation. The flags range starts with its
// slot already present. Replay has no allocation.
constexpr std::array<std::uint8_t, 12> body_unwind{1, 8, 3, 0, 8, 1, 0x58, 0, 1, 2, 0, 0};
constexpr std::array<std::uint8_t, 8> flags_unwind{1, 0, 1, 0, 0, 2, 0, 0};
constexpr std::array<std::uint8_t, 4> replay_unwind{1, 0, 0, 0};
constexpr std::array<std::uint8_t, 8> prologue{0x9c, 0x48, 0x81, 0xec, 0xc0, 0x02, 0x00, 0x00};
constexpr std::array<std::uint8_t, 7> release_frame{0x48, 0x81, 0xc4, 0xc0, 0x02, 0x00, 0x00};

bool address_slot(std::span<const std::uint8_t> body, std::size_t offset, std::uint8_t opcode) noexcept
{
    return offset >= 2 && offset <= body.size() && sizeof(std::uint64_t) <= body.size() - offset
        && body[offset - 2] == 0x48 && body[offset - 1] == opcode
        && std::ranges::all_of(body.subspan(offset, sizeof(std::uint64_t)),
                               [](std::uint8_t byte) { return byte == 0; });
}

}  // namespace

std::uint32_t windows_field_gateway_replay_offset() noexcept
{
    const auto offset = template_offset(field_gateway_template_end);
    return offset <= GeneratedFieldGateway{}.bytes.size() ? static_cast<std::uint32_t>(offset) : 0;
}

std::optional<GeneratedFieldGateway> generate_windows_field_gateway(
    std::uint64_t original_site, FieldGatewayTarget target, std::span<const std::uint8_t> replay) noexcept
{
    GeneratedFieldGateway result{};
    const auto replay_begin = windows_field_gateway_replay_offset();
    const auto flags_begin = template_offset(field_gateway_flags_begin);
    const auto site_slot = template_offset(field_gateway_site_value);
    const auto callback_slot = template_offset(field_gateway_callback_value);
    const auto context_slot = template_offset(field_gateway_context_value);
    if (original_site == 0 || !target.observe || replay.empty() || replay.size() > 16
        || replay_begin == 0 || flags_begin >= replay_begin
        || replay_begin - flags_begin != 1 || flags_begin < prologue.size() + release_frame.size()) {
        return std::nullopt;
    }
    const auto body = std::span(field_gateway_template_begin, flags_begin);
    if (!std::ranges::equal(body.first(prologue.size()), prologue)
        || !std::ranges::equal(body.last(release_frame.size()), release_frame)
        || field_gateway_template_begin[flags_begin] != 0x9d
        || !address_slot(body, site_slot, 0xb8) || !address_slot(body, callback_slot, 0xb8)
        || !address_slot(body, context_slot, 0xba) || site_slot + sizeof(original_site) > context_slot
        || context_slot + sizeof(std::uint64_t) > callback_slot) {
        return std::nullopt;
    }
    const auto replay_end = replay_begin + replay.size();
    const auto body_info = (replay_end + 3) & ~std::size_t{3};
    const auto flags_info = body_info + body_unwind.size();
    const auto replay_info = flags_info + flags_unwind.size();
    if (replay_info + replay_unwind.size() > result.bytes.size()) {
        return std::nullopt;
    }

    std::memcpy(result.bytes.data(), field_gateway_template_begin, replay_begin);
    std::memcpy(result.bytes.data() + site_slot, &original_site, sizeof(original_site));
    const auto callback = reinterpret_cast<std::uintptr_t>(target.observe);
    const auto context = reinterpret_cast<std::uintptr_t>(target.context);
    static_assert(sizeof(callback) == sizeof(std::uint64_t));
    std::memcpy(result.bytes.data() + callback_slot, &callback, sizeof(callback));
    std::memcpy(result.bytes.data() + context_slot, &context, sizeof(context));
    std::copy(replay.begin(), replay.end(), result.bytes.begin() + replay_begin);
    std::copy(body_unwind.begin(), body_unwind.end(), result.bytes.begin() + body_info);
    std::copy(flags_unwind.begin(), flags_unwind.end(), result.bytes.begin() + flags_info);
    std::copy(replay_unwind.begin(), replay_unwind.end(), result.bytes.begin() + replay_info);
    result.ranges = {{
        {0, static_cast<std::uint32_t>(flags_begin), static_cast<std::uint32_t>(body_info)},
        {static_cast<std::uint32_t>(flags_begin), replay_begin, static_cast<std::uint32_t>(flags_info)},
        {replay_begin, static_cast<std::uint32_t>(replay_end), static_cast<std::uint32_t>(replay_info)},
    }};
    result.used = replay_info + replay_unwind.size();
    return result;
}

}  // namespace pywel
