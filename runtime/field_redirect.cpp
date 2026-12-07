#include "field_redirect.hpp"

#include <algorithm>
#include <limits>

namespace pywel {
namespace {

auto source_span(const FieldRelayCode& relay, const std::array<std::uint8_t, 9>& bytes) noexcept
{
    return std::span(bytes).first(relay.site_size);
}

}  // namespace

FieldRedirectTransaction::FieldRedirectTransaction(std::span<const FieldRelayCode> plan,
                                                   FieldRedirectBackend backend) noexcept
    : plan_(std::span(storage_).first(plan.size() <= storage_.size() ? plan.size() : 0)), backend_(backend)
{
    if (!plan_.empty()) {
        std::ranges::copy(plan, storage_.begin());
    }
}

FieldRedirectState FieldRedirectTransaction::state() const noexcept
{
    if (held_) {
        return FieldRedirectState::barrier_held;
    }
    return pending_sites_ == 0 ? FieldRedirectState::idle : FieldRedirectState::redirected;
}

bool FieldRedirectTransaction::valid_plan() const noexcept
{
    for (std::size_t i = 0; i < plan_.size(); ++i) {
        const auto& relay = plan_[i];
        if (relay.site_size < 5 || relay.site_size > relay.original.size() || relay.site == 0
            || relay.site > std::numeric_limits<std::uint64_t>::max() - relay.site_size
            || relay.redirect[0] != 0xe8
            || std::ranges::equal(source_span(relay, relay.original), source_span(relay, relay.redirect))) {
            return false;
        }
        for (const auto& other : std::span(plan_).first(i)) {
            if (relay.site < other.site + other.site_size && other.site < relay.site + relay.site_size) {
                return false;
            }
        }
    }
    return !plan_.empty();
}

bool FieldRedirectTransaction::acquire() noexcept
{
    held_ = backend_.acquire(backend_.context);
    return held_;
}

bool FieldRedirectTransaction::finish() noexcept
{
    held_ = !backend_.finish(backend_.context);
    if (!held_) {
        owns_held_spans_ = false;
    }
    return !held_;
}

bool FieldRedirectTransaction::matches(const FieldRelayCode& relay,
                                       const std::array<std::uint8_t, 9>& bytes) const noexcept
{
    std::array<std::uint8_t, 9> observed{};
    const auto dest = std::span(observed).first(relay.site_size);
    return backend_.read(backend_.context, relay.site, dest) == dest.size()
        && std::ranges::equal(dest, source_span(relay, bytes));
}

bool FieldRedirectTransaction::install(bool (*prepare)(void*) noexcept, void* context) noexcept
{
    if (state() != FieldRedirectState::idle || !backend_.acquire || !backend_.finish
        || !backend_.read || !backend_.write || !valid_plan() || !acquire()) {
        return false;
    }
    for (const auto& relay : plan_) {
        if (!matches(relay, relay.original)) {
            finish();
            return false;
        }
    }
    if (prepare && !prepare(context)) {
        finish();
        return false;
    }
    owns_held_spans_ = true;
    for (const auto& relay : plan_) {
        // A failed write still owns this span until verified restoration.
        ++pending_sites_;
        if (!backend_.write(backend_.context, relay.site, source_span(relay, relay.redirect))
            || !matches(relay, relay.redirect)) {
            restore_held();
            return false;
        }
    }
    if (finish()) {
        return true;
    }
    restore_held();
    return false;
}

bool FieldRedirectTransaction::restore() noexcept
{
    if (pending_sites_ == 0) {
        return !held_ || finish();
    }
    if (!held_ && !acquire()) {
        return false;
    }
    if (!owns_held_spans_) {
        // Exclusion was released after installation. Reacquiring it
        // does not turn intervening changes into our partial writes.
        for (const auto& relay : plan_) {
            if (!matches(relay, relay.redirect)) {
                finish();
                return false;
            }
        }
        owns_held_spans_ = true;
    }
    return restore_held();
}

bool FieldRedirectTransaction::restore_held() noexcept
{
    while (pending_sites_ != 0) {
        const auto& relay = plan_[pending_sites_ - 1];
        std::array<std::uint8_t, 9> observed{};
        const auto dest = std::span(observed).first(relay.site_size);
        if (backend_.read(backend_.context, relay.site, dest) != dest.size()) {
            return false;
        }
        for (std::size_t i = 0; i < dest.size(); ++i) {
            if (dest[i] != relay.original[i] && dest[i] != relay.redirect[i]) {
                return false;
            }
        }
        const auto original = source_span(relay, relay.original);
        if (!std::ranges::equal(dest, original)
            && (!backend_.write(backend_.context, relay.site, original) || !matches(relay, relay.original))) {
            return false;
        }
        --pending_sites_;
    }
    return finish();
}

}  // namespace pywel
