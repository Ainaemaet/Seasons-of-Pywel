#include "field_redirect.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using namespace pywel;
using RelayPlan = std::array<FieldRelayCode, field_relay_count>;

void require(bool pass, const char* message)
{
    if (!pass) {
        throw std::runtime_error(message);
    }
}

class RedirectFixture {
public:
    explicit RedirectFixture(const RelayPlan& plan) noexcept : plan_(plan)
    {
        for (std::size_t i = 0; i < sites.size(); ++i) {
            sites[i] = plan_[i].original;
        }
    }

    FieldRedirectBackend backend() noexcept { return {this, acquire, finish, read, write}; }

    bool exact(bool redirected) const noexcept
    {
        for (std::size_t i = 0; i < sites.size(); ++i) {
            const auto& relay = plan_[i];
            if (sites[i] != (redirected ? relay.redirect : relay.original)) {
                return false;
            }
        }
        return true;
    }

    struct Write {
        std::size_t slot = 0;
        bool redirect = false;
    };

    struct Fault {
        std::size_t attempt = 0;
        std::size_t prefix = 0;
        bool success = false;
        bool unexpected_byte = false;
    };

    std::array<std::array<std::uint8_t, 9>, field_relay_count> sites{};
    std::array<Write, 2 * field_relay_count + 2> writes{};
    std::array<Fault, 2> faults{};
    std::size_t written = 0;
    std::size_t read_count = 0;
    std::size_t acquired = 0;
    std::size_t finished = 0;
    std::size_t short_slot = field_relay_count;
    std::size_t short_after_writes = 0;
    unsigned failed_finishes = 0;
    bool refuse_acquire = false;
    bool held = false;
    bool invalid_access = false;

private:
    std::size_t slot(std::uint64_t address, std::size_t size) const noexcept
    {
        for (std::size_t i = 0; i < plan_.size(); ++i) {
            if (plan_[i].site == address && plan_[i].site_size == size) {
                return i;
            }
        }
        return plan_.size();
    }

    static bool acquire(void* context) noexcept
    {
        auto& host = *static_cast<RedirectFixture*>(context);
        ++host.acquired;
        if (host.held) {
            host.invalid_access = true;
            return false;
        }
        host.held = !host.refuse_acquire;
        return host.held;
    }

    static bool finish(void* context) noexcept
    {
        auto& host = *static_cast<RedirectFixture*>(context);
        ++host.finished;
        if (!host.held) {
            host.invalid_access = true;
            return false;
        }
        if (host.failed_finishes != 0) {
            --host.failed_finishes;
            return false;
        }
        host.held = false;
        return true;
    }

    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
    {
        auto& host = *static_cast<RedirectFixture*>(context);
        const auto i = host.slot(address, bytes.size());
        if (!host.held || i == host.sites.size()) {
            host.invalid_access = true;
            return 0;
        }
        ++host.read_count;
        const auto count = i == host.short_slot && host.written >= host.short_after_writes
            ? bytes.size() - 1 : bytes.size();
        std::copy_n(host.sites[i].begin(), count, bytes.begin());
        return count;
    }

    static bool write(void* context, std::uint64_t address, std::span<const std::uint8_t> bytes) noexcept
    {
        auto& host = *static_cast<RedirectFixture*>(context);
        const auto i = host.slot(address, bytes.size());
        if (!host.held || i == host.sites.size() || host.written >= host.writes.size()) {
            host.invalid_access = true;
            return false;
        }
        const auto& relay = host.plan_[i];
        const auto redirect = std::ranges::equal(bytes, std::span(relay.redirect).first(bytes.size()));
        if (!redirect && !std::ranges::equal(bytes, std::span(relay.original).first(bytes.size()))) {
            host.invalid_access = true;
            return false;
        }
        host.writes[host.written++] = {i, redirect};
        for (const auto& fault : host.faults) {
            if (fault.attempt != host.written) {
                continue;
            }
            std::copy_n(bytes.begin(), std::min(bytes.size(), fault.prefix), host.sites[i].begin());
            if (fault.unexpected_byte) {
                auto& byte = host.sites[i][0];
                byte = static_cast<std::uint8_t>(relay.original[0] + 1);
                if (byte == relay.redirect[0]) {
                    ++byte;
                }
            }
            return fault.success;
        }
        std::ranges::copy(bytes, host.sites[i].begin());
        return true;
    }

    const RelayPlan& plan_;
};

void verify_success(const RelayPlan& plan)
{
    RedirectFixture host(plan);
    FieldRedirectTransaction transaction(plan, host.backend());
    require(transaction.state() == FieldRedirectState::idle && transaction.restore() && host.acquired == 0,
            "an idle transaction touched the backend");
    host.refuse_acquire = true;
    require(!transaction.install() && host.read_count == 0 && host.written == 0 && !host.held,
            "refused exclusion touched the source");
    host.refuse_acquire = false;
    require(transaction.install() && transaction.state() == FieldRedirectState::redirected
            && host.exact(true) && !host.held && host.written == plan.size() && !transaction.install(),
            "a successful installation did not publish the exact twelve redirects");
    host.refuse_acquire = true;
    require(!transaction.restore() && transaction.state() == FieldRedirectState::redirected && host.exact(true),
            "refused restoration exclusion changed active redirects");
    host.refuse_acquire = false;
    require(transaction.restore() && transaction.state() == FieldRedirectState::idle && host.exact(false)
            && !host.held && !host.invalid_access && host.written == 2 * plan.size(),
            "full restoration did not return the exact original twelve spans");
    for (std::size_t i = 0; i < plan.size(); ++i) {
        const auto installed = host.writes[i];
        const auto restored = host.writes[plan.size() + i];
        require(installed.redirect && installed.slot == i
                && !restored.redirect && restored.slot == plan.size() - i - 1,
                "site writes did not follow the expected install and reverse restoration order");
    }
}

void verify_preflight(const RelayPlan& plan)
{
    for (std::size_t slot = 0; slot < plan.size(); ++slot) {
        RedirectFixture host(plan);
        FieldRedirectTransaction transaction(plan, host.backend());
        host.sites[slot][plan[slot].site_size - 1] ^= 1;
        require(!transaction.install() && host.written == 0 && !host.held
                && transaction.state() == FieldRedirectState::idle && !host.invalid_access,
                "a changed source span was written before whole-plan preflight");
    }

    RedirectFixture host(plan);
    FieldRedirectTransaction transaction(plan, host.backend());
    host.short_slot = plan.size() - 1;
    host.failed_finishes = 1;
    require(!transaction.install() && transaction.state() == FieldRedirectState::barrier_held
            && host.held && host.written == 0 && transaction.restore() && !host.held,
            "short preflight or failed barrier completion did not retain and release safely");

    auto malformed = plan;
    malformed[0].site = std::numeric_limits<std::uint64_t>::max();
    FieldRedirectTransaction overflow(malformed, host.backend());
    malformed = plan;
    malformed[1].site = malformed[0].site;
    FieldRedirectTransaction overlap(malformed, host.backend());
    const auto acquired = host.acquired;
    require(!overflow.install() && !overlap.install() && host.acquired == acquired,
            "invalid source ranges acquired the barrier");
}

void verify_install_failures(const RelayPlan& plan)
{
    for (std::size_t i = 0; i < plan.size(); ++i) {
        RedirectFixture host(plan);
        FieldRedirectTransaction transaction(plan, host.backend());
        host.faults[0] = {i + 1, 2, i % 2 == 0};
        require(!transaction.install() && host.exact(false) && !host.held
                && transaction.state() == FieldRedirectState::idle && !host.invalid_access,
                "a partial write or successful short write did not roll back");
    }

    RedirectFixture host(plan);
    FieldRedirectTransaction transaction(plan, host.backend());
    host.failed_finishes = 2;
    require(!transaction.install() && host.exact(false) && host.held
            && transaction.state() == FieldRedirectState::barrier_held && !transaction.install(),
            "a publication barrier failure released redirected or unsettled bytes");
    require(transaction.restore() && !host.held && transaction.state() == FieldRedirectState::idle,
            "barrier completion could not be retried after byte rollback");
}

void verify_recovery(const RelayPlan& plan)
{
    {
        RedirectFixture host(plan);
        FieldRedirectTransaction transaction(plan, host.backend());
        host.faults[0] = {4, 3, false};
        host.faults[1] = {5, 1, false};
        require(!transaction.install() && host.held && host.written == 5
                && transaction.state() == FieldRedirectState::barrier_held && !transaction.install(),
                "partial rollback did not retain exclusion and the unresolved prefix");
        require(transaction.restore() && host.exact(false) && !host.held
                && host.acquired == 1 && !host.invalid_access,
                "rollback retry lost the original spans or acquired a second barrier");
    }
    {
        RedirectFixture host(plan);
        FieldRedirectTransaction transaction(plan, host.backend());
        host.short_slot = 2;
        host.short_after_writes = 3;
        require(!transaction.install() && host.held && host.written == 3
                && transaction.state() == FieldRedirectState::barrier_held,
                "unreadable post-write span released exclusion");
        host.short_slot = field_relay_count;
        require(transaction.restore() && host.exact(false) && !host.held,
                "readable retry could not restore an uncertain write");
    }
    {
        RedirectFixture host(plan);
        FieldRedirectTransaction transaction(plan, host.backend());
        host.faults[0] = {1, 1, false, true};
        require(!transaction.install() && host.held && host.written == 1 && !transaction.restore()
                && host.written == 1 && transaction.state() == FieldRedirectState::barrier_held,
                "an unexpected byte was overwritten or allowed to execute");
        // The fixture can establish the original contents without a native repair.
        host.sites[0] = plan[0].original;
        require(transaction.restore() && host.exact(false) && !host.held,
                "known original bytes could not complete retained exclusion");
    }
}

void verify_foreign_change(const RelayPlan& plan)
{
    RedirectFixture host(plan);
    FieldRedirectTransaction transaction(plan, host.backend());
    require(transaction.install(), "foreign-change fixture could not establish redirects");

    const auto& last = plan.back();
    const auto difference = std::mismatch(last.original.begin(), last.original.end(), last.redirect.begin());
    const auto offset = static_cast<std::size_t>(difference.first - last.original.begin());
    host.sites.back()[offset] = last.original[offset];
    host.failed_finishes = 1;
    require(!transaction.restore() && host.held && host.written == plan.size()
            && transaction.state() == FieldRedirectState::barrier_held,
            "foreign change or failed barrier exit triggered restoration writes");
    require(!transaction.restore() && !host.held && host.written == plan.size()
            && transaction.state() == FieldRedirectState::redirected,
            "a held barrier was mistaken for ownership of an intervening mixed span");
    host.sites.back() = last.redirect;
    require(transaction.restore() && host.exact(false) && !host.held && !host.invalid_access,
            "the exact matching redirect could not be restored after retry");
}

}  // namespace

void verify_field_redirect_transaction(const std::array<pywel::FieldRelayCode, pywel::field_relay_count>& plan)
{
    verify_success(plan);
    verify_preflight(plan);
    verify_install_failures(plan);
    verify_recovery(plan);
    verify_foreign_change(plan);
    std::cout << "Verified detached relay preflight, verified restoration, and retained rollback exclusion\n";
}
