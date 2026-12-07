#include "native_controller.hpp"

#include <algorithm>

namespace pywel::menu {
namespace {

bool matches(const AlmanacControllerIdentity& selected, const NativeAlmanacControllerCopy& copy) noexcept
{
    return copy.generation == selected.generation && copy.producer.address == selected.producer
        && native_bytes::present(copy.producer, 0x24)
        && native_bytes::value_at<std::uint32_t>(copy.producer.bytes, 0x20) == selected.user_index;
}

}  // namespace

std::optional<ObservedAlmanacControllerPoll> match_almanac_controller_poll(
    const AlmanacControllerIdentity& selected, const NativeAlmanacControllerPoll& poll) noexcept
{
    if (selected.producer == 0 || selected.generation == 0 || selected.user_index >= 4
        || poll.call_rva != 0x30d6c87 || poll.return_rva != 0x30d6c8d
        || poll.user_argument != selected.user_index || !matches(selected, poll.before)
        || !matches(selected, poll.after)) {
        return std::nullopt;
    }
    if (poll.result == 0x48f) {
        return ObservedAlmanacControllerPoll{selected, std::nullopt};
    }
    if (poll.result != 0 || poll.output_argument == 0 || poll.output.address != poll.output_argument
        || !native_bytes::present(poll.output, 16)) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 16> state{};
    std::copy_n(poll.output.bytes.begin(), state.size(), state.begin());
    return ObservedAlmanacControllerPoll{selected, state};
}

}  // namespace pywel::menu
