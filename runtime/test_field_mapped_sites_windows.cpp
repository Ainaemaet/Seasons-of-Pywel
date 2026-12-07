#include "field_execution_gate.hpp"
#include "field_mapped_sites_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace {

using namespace pywel;

constexpr std::size_t page_bytes = 0x1000;
constexpr std::array<std::uint8_t, 9> original{0x48, 0x89, 0xc1, 0x48, 0x89, 0xd0, 0x90, 0x90, 0x90};
constexpr std::array<std::uint8_t, 9> redirect{0xe8, 0x12, 0x34, 0x56, 0x00, 0x90, 0x90, 0x90, 0x90};

constexpr auto fixture_bytes() noexcept
{
    std::array<std::uint8_t, 2 * page_bytes> bytes{};
    std::ranges::copy(original, bytes.begin() + 0x40);
    std::ranges::copy(original, bytes.begin() + page_bytes - 3);
    return bytes;
}

#pragma section(".pysites", read, execute)
__declspec(allocate(".pysites")) alignas(4096) constinit const auto source = fixture_bytes();

struct ExclusionFixture {
    FieldSiteExclusion callbacks() noexcept { return {this, acquire, finish}; }

    CooperativeFieldExecution execution;
    std::optional<CooperativeFieldExecution::Exclusion> held;
    unsigned acquired = 0;
    unsigned fail_finish = 0;
    unsigned finished = 0;

private:
    static bool acquire(void* context) noexcept
    {
        auto& fixture = *static_cast<ExclusionFixture*>(context);
        auto permit = fixture.execution.try_exclude();
        if (!permit) {
            return false;
        }
        fixture.held.emplace(std::move(permit));
        ++fixture.acquired;
        return true;
    }

    static bool finish(void* context) noexcept
    {
        auto& fixture = *static_cast<ExclusionFixture*>(context);
        if (!fixture.held) {
            return false;
        }
        if (fixture.fail_finish) {
            --fixture.fail_finish;
            return false;
        }
        fixture.held.reset();
        ++fixture.finished;
        return true;
    }
};

std::uint32_t image_size(std::uint64_t image) noexcept
{
    const auto& dos = *reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto& nt = *reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + static_cast<unsigned>(dos.e_lfanew));
    return dos.e_magic == IMAGE_DOS_SIGNATURE && nt.Signature == IMAGE_NT_SIGNATURE
        ? nt.OptionalHeader.SizeOfImage : 0;
}

bool exact(std::span<const FieldRelayCode> plan, bool redirected) noexcept
{
    for (const auto& site : plan) {
        const auto* code = reinterpret_cast<const volatile std::uint8_t*>(site.site);
        const auto& expected = redirected ? site.redirect : site.original;
        for (std::size_t i = 0; i < site.site_size; ++i) {
            if (code[i] != expected[i]) {
                return false;
            }
        }
        for (const auto at : {site.site, site.site + site.site_size - 1}) {
            MEMORY_BASIC_INFORMATION page{};
            if (!VirtualQuery(reinterpret_cast<void*>(at), &page, sizeof(page))
                || page.Protect != PAGE_EXECUTE_READ || page.Type != MEM_IMAGE) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

int main()
{
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto bytes = image_size(image);
    const auto address = reinterpret_cast<std::uintptr_t>(source.data());
    std::array<FieldRelayCode, 2> plan{};
    plan[0].site = address + 0x40;
    plan[1].site = address + page_bytes - 3;
    for (auto& site : plan) {
        site.site_size = static_cast<std::uint8_t>(original.size());
        site.original = original;
        site.redirect = redirect;
    }
    if (address % page_bytes || !exact(plan, false)) {
        return 1;
    }

    ExclusionFixture fixture;
    WindowsFieldMappedSites sites(image, bytes, plan, fixture.callbacks());
    auto backend = sites.backend();
    FieldRedirectTransaction transaction(plan, backend);
    {
        const auto active = fixture.execution.try_enter();
        if (!active || transaction.install() || fixture.acquired || !exact(plan, false)) {
            return 2;
        }
    }
    std::array<std::uint8_t, 9> output{};
    if (backend.read(backend.context, plan[0].site, output) || backend.write(backend.context, plan[0].site, redirect)) {
        return 3;
    }

    if (!transaction.install() || !exact(plan, true) || fixture.acquired != 1 || fixture.finished != 1
        || !transaction.restore() || !exact(plan, false) || fixture.acquired != 2 || fixture.finished != 2) {
        return 4;
    }

    fixture.fail_finish = 2;
    if (transaction.install() || !exact(plan, false) || !fixture.held
        || transaction.state() != FieldRedirectState::barrier_held || fixture.execution.try_enter()) {
        return 5;
    }
    if (!transaction.restore() || fixture.held || !exact(plan, false)) {
        return 6;
    }

    auto changed = plan;
    changed.back().original[4] ^= 1;
    WindowsFieldMappedSites changed_sites(image, bytes, changed, fixture.callbacks());
    FieldRedirectTransaction changed_transaction(changed, changed_sites.backend());
    if (changed_transaction.install() || fixture.held || !exact(plan, false)) {
        return 7;
    }

    const auto admitted = fixture.acquired;
    WindowsFieldMappedSites wrong_image(image + page_bytes, bytes, plan, fixture.callbacks());
    FieldRedirectTransaction wrong_transaction(plan, wrong_image.backend());
    if (wrong_transaction.install() || fixture.acquired != admitted || !exact(plan, false)) {
        return 8;
    }

    std::puts("Verified mapped-image write/restore across two executable pages, held exclusion on failed release, and refusal of changed bytes.");
}
