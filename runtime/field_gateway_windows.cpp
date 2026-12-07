#include "field_gateway_windows.hpp"

#include <algorithm>
#include <cstring>
#include <intrin.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" {
extern const std::uint8_t field_gateway_template_begin[];
extern const std::uint8_t field_gateway_flags_begin[];
extern const std::uint8_t field_gateway_template_end[];
extern const std::uint8_t field_gateway_site_value[];
extern const std::uint8_t field_gateway_callback_value[];
extern const std::uint8_t field_gateway_context_value[];
extern const std::uint8_t field_gateway_save_mask[];
extern const std::uint8_t field_gateway_restore_mask[];
}

namespace pywel {
namespace {

std::uintptr_t template_offset(const std::uint8_t* label) noexcept
{
    return reinterpret_cast<std::uintptr_t>(label)
        - reinterpret_cast<std::uintptr_t>(field_gateway_template_begin);
}

constexpr std::uint64_t avx_state = 0x7;
constexpr std::uint64_t wide_state = avx_state | 0xe0;
constexpr std::uint32_t xsave_capacity = 0xc00;
constexpr std::uint32_t frame = windows_field_gateway_frame_bytes;
static_assert(0x2c0 + 63 + xsave_capacity <= frame && frame + 16 < 0x1000 && frame % 16 == 0);

constexpr bool qualified_xsave(std::uint64_t xcr0, std::uint64_t os_enabled,
                               std::uint32_t supported, std::uint32_t bytes) noexcept
{
    return (xcr0 == avx_state || xcr0 == wide_state) && (os_enabled & wide_state) == xcr0
        && (supported & xcr0) == xcr0 && bytes >= (xcr0 == wide_state ? 0x980u : 0x340u)
        && bytes <= xsave_capacity;
}

static_assert(qualified_xsave(0x7, 0x7, 0xe7, 0x340));
static_assert(qualified_xsave(0xe7, 0x8e7, 0xe7, 0xa80));
static_assert(!qualified_xsave(0x27, 0x27, 0xe7, 0xa80));
static_assert(!qualified_xsave(0xe7, 0x7, 0xe7, 0xa80));
static_assert(!qualified_xsave(0xe7, 0xe7, 0x7, 0xa80));
static_assert(!qualified_xsave(0x207, 0x207, 0x207, 0xa80));
static_assert(!qualified_xsave(0xe7, 0xe7, 0xe7, 0x340));
static_assert(!qualified_xsave(0xe7, 0xe7, 0xe7, 0xc01));

std::optional<std::uint32_t> current_xsave_mask() noexcept
{
    int registers[4]{};
    __cpuid(registers, 0);
    if (registers[0] < 0xd || !IsProcessorFeaturePresent(PF_AVX_INSTRUCTIONS_AVAILABLE)) {
        return std::nullopt;
    }
    __cpuid(registers, 1);
    constexpr unsigned features = (1u << 26) | (1u << 27) | (1u << 28);
    if ((static_cast<unsigned>(registers[2]) & features) != features) {
        return std::nullopt;
    }

    const auto xcr0 = _xgetbv(0);
    __cpuidex(registers, 0xd, 0);
    const auto supported = static_cast<std::uint32_t>(registers[0]);
    const auto size = static_cast<std::uint32_t>(registers[1]);
    if (!qualified_xsave(xcr0, GetEnabledXStateFeatures(), supported, size)) {
        return std::nullopt;
    }
    struct StateComponent { int index; std::uint32_t bytes; };
    constexpr std::array components{StateComponent{2, 0x100}, StateComponent{5, 0x40},
                                    StateComponent{6, 0x200}, StateComponent{7, 0x400}};
    std::uint32_t end = 0x240;
    for (const auto component : components) {
        if ((xcr0 & (std::uint64_t{1} << component.index)) == 0) {
            continue;
        }
        __cpuidex(registers, 0xd, component.index);
        const auto offset = static_cast<std::uint32_t>(registers[1]);
        if (static_cast<std::uint32_t>(registers[0]) != component.bytes || offset < end
            || offset > size || component.bytes > size - offset) {
            return std::nullopt;
        }
        end = offset + component.bytes;
    }
    return static_cast<std::uint32_t>(xcr0);
}

// Version 1, no handler. The separate flags range starts with its slot
// already present. The replay has no allocation.
constexpr auto frame_low = static_cast<std::uint8_t>(frame);
constexpr auto frame_high = static_cast<std::uint8_t>(frame >> 8);
constexpr auto alloc_low = static_cast<std::uint8_t>(frame / 8);
constexpr auto alloc_high = static_cast<std::uint8_t>((frame / 8) >> 8);
constexpr std::array<std::uint8_t, 12> body_unwind{1, 8, 3, 0, 8, 1, alloc_low, alloc_high, 1, 2, 0, 0};
constexpr std::array<std::uint8_t, 8> flags_unwind{1, 0, 1, 0, 0, 2, 0, 0};
constexpr std::array<std::uint8_t, 4> replay_unwind{1, 0, 0, 0};
constexpr std::array<std::uint8_t, 8> prologue{0x9c, 0x48, 0x81, 0xec, frame_low, frame_high, 0, 0};
constexpr std::array<std::uint8_t, 7> release_frame{0x48, 0x81, 0xc4, frame_low, frame_high, 0, 0};

bool address_slot(std::span<const std::uint8_t> body, std::size_t offset, std::uint8_t opcode) noexcept
{
    return offset >= 2 && offset <= body.size() && sizeof(std::uint64_t) <= body.size() - offset
        && body[offset - 2] == 0x48 && body[offset - 1] == opcode
        && std::ranges::all_of(body.subspan(offset, sizeof(std::uint64_t)),
                               [](std::uint8_t byte) { return byte == 0; });
}

bool mask_slot(std::span<const std::uint8_t> body, std::size_t offset,
               std::span<const std::uint8_t, 4> instruction) noexcept
{
    constexpr auto immediate = sizeof(std::uint32_t);
    return offset >= 1 && offset <= body.size() && immediate + instruction.size() <= body.size() - offset
        && body[offset - 1] == 0xb8
        && std::ranges::all_of(body.subspan(offset, immediate), [](std::uint8_t byte) { return byte == 0; })
        && std::ranges::equal(body.subspan(offset + immediate, instruction.size()), instruction);
}

}  // namespace

std::uint32_t windows_field_gateway_replay_offset() noexcept
{
    const auto offset = template_offset(field_gateway_template_end);
    return offset <= GeneratedFieldGateway{}.bytes.size() ? static_cast<std::uint32_t>(offset) : 0;
}

std::optional<GeneratedFieldGateway> generate_windows_field_gateway(
    std::uint64_t original_site, FieldGatewayTarget target, std::span<const std::uint8_t> replay,
    std::span<const std::uint8_t> prefix) noexcept
{
    GeneratedFieldGateway result{};
    const auto template_size = windows_field_gateway_replay_offset();
    const auto flags_begin = template_offset(field_gateway_flags_begin);
    const auto site_slot = template_offset(field_gateway_site_value);
    const auto callback_slot = template_offset(field_gateway_callback_value);
    const auto context_slot = template_offset(field_gateway_context_value);
    const auto save_slot = template_offset(field_gateway_save_mask);
    const auto restore_slot = template_offset(field_gateway_restore_mask);
    if (original_site == 0 || !target.observe || replay.empty() || replay.size() > 16
        || prefix.size() > 9 || (!prefix.empty() && (replay.size() != 1 || replay.front() != 0xc3))
        || template_size == 0 || flags_begin >= template_size
        || template_size - flags_begin != 1 || flags_begin < prologue.size() + release_frame.size()) {
        return std::nullopt;
    }
    constexpr std::array<std::uint8_t, 4> xsave{0x49, 0x0f, 0xae, 0x22};
    constexpr std::array<std::uint8_t, 4> xrstor{0x49, 0x0f, 0xae, 0x2a};
    const auto body = std::span(field_gateway_template_begin, flags_begin);
    if (!std::ranges::equal(body.first(prologue.size()), prologue)
        || !std::ranges::equal(body.last(release_frame.size()), release_frame)
        || field_gateway_template_begin[flags_begin] != 0x9d
        || !address_slot(body, site_slot, 0xb8) || !address_slot(body, callback_slot, 0xb8)
        || !address_slot(body, context_slot, 0xba) || !mask_slot(body, save_slot, xsave)
        || !mask_slot(body, restore_slot, xrstor)
        || site_slot + sizeof(original_site) > save_slot || save_slot + sizeof(std::uint32_t) > context_slot
        || context_slot + sizeof(std::uint64_t) > callback_slot
        || callback_slot + sizeof(std::uint64_t) > restore_slot) {
        return std::nullopt;
    }
    const auto prefix_size = static_cast<std::uint32_t>(prefix.size());
    const auto replay_begin = prefix_size + template_size;
    const auto replay_end = replay_begin + replay.size();
    const auto body_info = (replay_end + 3) & ~std::size_t{3};
    const auto flags_info = body_info + body_unwind.size();
    const auto replay_info = flags_info + flags_unwind.size();
    if (replay_info + replay_unwind.size() > result.bytes.size()) {
        return std::nullopt;
    }

    const auto mask = current_xsave_mask();
    if (!mask) {
        return std::nullopt;
    }

    std::ranges::copy(prefix, result.bytes.begin());
    auto* const generated_body = result.bytes.data() + prefix_size;
    std::memcpy(generated_body, field_gateway_template_begin, template_size);
    std::memcpy(generated_body + save_slot, &*mask, sizeof(*mask));
    std::memcpy(generated_body + restore_slot, &*mask, sizeof(*mask));
    std::memcpy(generated_body + site_slot, &original_site, sizeof(original_site));
    const auto callback = reinterpret_cast<std::uintptr_t>(target.observe);
    const auto context = reinterpret_cast<std::uintptr_t>(target.context);
    static_assert(sizeof(callback) == sizeof(std::uint64_t));
    std::memcpy(generated_body + callback_slot, &callback, sizeof(callback));
    std::memcpy(generated_body + context_slot, &context, sizeof(context));
    std::copy(replay.begin(), replay.end(), result.bytes.begin() + replay_begin);
    std::copy(body_unwind.begin(), body_unwind.end(), result.bytes.begin() + body_info);
    std::copy(flags_unwind.begin(), flags_unwind.end(), result.bytes.begin() + flags_info);
    std::copy(replay_unwind.begin(), replay_unwind.end(), result.bytes.begin() + replay_info);
    if (prefix_size) {
        result.prefix = GatewayUnwindRange{0, prefix_size, static_cast<std::uint32_t>(replay_info)};
    }
    const auto flags_at = prefix_size + static_cast<std::uint32_t>(flags_begin);
    result.ranges = {{
        {prefix_size, flags_at, static_cast<std::uint32_t>(body_info)},
        {flags_at, replay_begin, static_cast<std::uint32_t>(flags_info)},
        {replay_begin, static_cast<std::uint32_t>(replay_end), static_cast<std::uint32_t>(replay_info)},
    }};
    result.used = replay_info + replay_unwind.size();
    return result;
}

}  // namespace pywel
