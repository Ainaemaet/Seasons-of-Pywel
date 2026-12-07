#include "native_frame_resources.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {

using namespace pywel::menu;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template<std::size_t Size>
void put(std::array<std::uint8_t, Size>& bytes, std::size_t offset, std::uint64_t value)
{
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

struct FrameFixture {
    static constexpr std::uint64_t window = 0x1000;
    static constexpr std::uint64_t wrapper_address = 0x2000;
    static constexpr std::uint64_t queue_owner_address = 0x3000;
    static constexpr std::uint64_t graphics_owner_address = 0x4000;
    static constexpr std::uint64_t factory = 0x5000;
    static constexpr std::uint64_t queue = 0x6000;
    static constexpr std::uint64_t chain1 = 0x7000;
    static constexpr std::uint64_t chain4 = 0x7100;
    static constexpr std::uint64_t device = 0x8000;

    std::array<std::uint8_t, 0xb0> wrapper{};
    std::array<std::uint8_t, 0x3f0> queue_owner{};
    std::array<std::uint8_t, 0x958> graphics_owner{};
    NativeAlmanacFrameCreation creation{
        {{1, {wrapper_address, wrapper}}, {queue_owner_address, queue_owner}},
        {graphics_owner_address, graphics_owner},
        0x40f62fc, 0, factory, window, queue, chain1, 0x40f6378, 0, chain1, chain4, 0, device, device
    };
    NativeAlmanacPresent present{creation.frame, 0x40f6b0b, chain4, 0};
    NativeAlmanacTeardown teardown{creation.frame.chain, 0x40f6780};

    FrameFixture()
    {
        put(wrapper, 0x8, window);
        put(wrapper, 0x38, queue_owner_address);
        put(wrapper, 0x40, graphics_owner_address);
        put(wrapper, 0xa8, chain4);
        put(queue_owner, 0x3e8, queue);
        put(graphics_owner, 0x950, factory);
    }

    void advance_generation()
    {
        ++creation.frame.chain.generation;
        present.frame.chain.generation = creation.frame.chain.generation;
        teardown.chain.generation = creation.frame.chain.generation;
    }
};

void check_frame_owner()
{
    FrameFixture fixture;
    auto& wrapper = fixture.wrapper;
    auto& queue_owner = fixture.queue_owner;
    auto& creation = fixture.creation;
    auto& present = fixture.present;
    const auto& teardown = fixture.teardown;
    constexpr auto window = FrameFixture::window;
    constexpr auto queue = FrameFixture::queue;
    constexpr auto chain1 = FrameFixture::chain1;
    constexpr auto chain4 = FrameFixture::chain4;
    NativeAlmanacFrameOwner owner{window};
    require(!owner.matches_present(present), "unbound frame admitted");
    require(!NativeAlmanacFrameOwner{0}.accept_creation(creation), "missing game HWND admitted");
    require(!NativeAlmanacFrameOwner{window + 1}.accept_creation(creation), "another window admitted");

    auto invalid = creation;
    invalid.create_call_rva = 0x40f616b;
    require(!owner.accept_creation(invalid), "assisted creation admitted through the direct route");
    invalid = creation;
    invalid.create_result = -1;
    require(!owner.accept_creation(invalid), "failed creation admitted");
    invalid = creation;
    invalid.query_result = -1;
    require(!owner.accept_creation(invalid), "failed QueryInterface admitted");
    invalid = creation;
    invalid.query_receiver = chain4;
    require(!owner.accept_creation(invalid), "QueryInterface on another chain admitted");
    invalid = creation;
    invalid.queue_type = 2;
    require(!owner.accept_creation(invalid), "non-direct queue admitted");
    invalid = creation;
    invalid.chain_device_identity++;
    require(!owner.accept_creation(invalid), "different queue and swap-chain devices admitted");
    invalid = creation;
    invalid.factory_receiver++;
    require(!owner.accept_creation(invalid), "unrelated factory admitted");
    invalid = creation;
    invalid.frame.queue_owner.bytes = invalid.frame.queue_owner.bytes.first(0x3ef);
    require(!owner.accept_creation(invalid), "truncated queue owner admitted");

    require(owner.accept_creation(creation), "direct game chain refused");
    require(owner.matches_present(present), "active game Present refused");
    require(!owner.accept_creation(creation), "second creation silently replaced the active binding");
    auto wrong_present = present;
    wrong_present.receiver = chain1;
    require(!owner.matches_present(wrong_present), "different chain receiver admitted");
    wrong_present = present;
    wrong_present.call_rva = 0x40f6b39;
    require(!owner.matches_present(wrong_present), "frame statistics call admitted as Present");
    wrong_present = present;
    wrong_present.flags = 1;
    require(!owner.matches_present(wrong_present), "DXGI test present admitted as a frame");
    wrong_present = present;
    wrong_present.frame.chain.wrapper.address++;
    require(!owner.matches_present(wrong_present), "unrelated wrapper admitted");
    wrong_present = present;
    wrong_present.frame.chain.generation++;
    require(!owner.matches_present(wrong_present), "uncaptured generation admitted");
    put(wrapper, 0x8, window + 1);
    require(!owner.matches_present(present), "window replacement admitted");
    put(wrapper, 0x8, window);
    put(wrapper, 0xa8, chain1);
    require(!owner.matches_present(present), "swap-chain replacement admitted");
    put(wrapper, 0xa8, chain4);
    put(queue_owner, 0x3e8, queue + 1);
    require(!owner.matches_present(present), "replacement queue admitted during Present");

    auto wrong_teardown = teardown;
    wrong_teardown.entry_rva = 0x40f680d;
    require(!owner.accept_teardown(wrong_teardown), "unrelated entry retired the chain");
    wrong_teardown = teardown;
    wrong_teardown.chain.generation++;
    require(!owner.accept_teardown(wrong_teardown), "another generation retired the chain");
    require(owner.accept_teardown(teardown), "teardown refused after queue replacement");
    require(!owner.matches_present(present), "retired frame admitted");
    require(!owner.accept_creation(creation), "retired generation rebound at the same addresses");

    put(queue_owner, 0x3e8, queue);
    creation.frame.chain.generation++;
    require(owner.accept_creation(creation), "new generation at reused addresses refused");
    require(!owner.matches_present(present), "delayed old Present admitted after rebind");
    require(!owner.accept_teardown(teardown), "delayed old teardown retired the new binding");
    present.frame.chain.generation = creation.frame.chain.generation;
    require(owner.matches_present(present), "current Present refused after rebind");
}

class FrameBackendDouble final : public AlmanacFrameBackend {
public:
    AlmanacFrameCompletion completed{};
    bool preparation_succeeds = true;
    AlmanacRecordResult recording = AlmanacRecordResult::recorded;
    bool signaling_succeeds = true;
    unsigned preparations = 0;
    unsigned recordings = 0;
    unsigned executions = 0;
    unsigned signals = 0;
    unsigned releases = 0;
    bool premature_release = false;
    bool finish_wait = false;
    AlmanacFrameWait wait_result = AlmanacFrameWait::pending;
    unsigned waits = 0;
    std::uint64_t wait_target = 0;
    std::uint64_t fence_queued = 0;

    bool prepare(std::uint64_t queue, std::uint64_t chain, std::uint32_t count) noexcept override
    {
        ++preparations;
        completed = {};
        fence_queued = 0;
        return preparation_succeeds && queue == FrameFixture::queue && chain == FrameFixture::chain4 && count == 2;
    }

    AlmanacFrameCompletion completion() noexcept override { return completed; }

    AlmanacFrameWait wait_for_completion(std::uint64_t value, std::uint32_t milliseconds) noexcept override
    {
        ++waits;
        wait_target = value;
        if (milliseconds > max_wait_milliseconds || value > fence_queued) {
            return AlmanacFrameWait::failed;
        }
        if (finish_wait) {
            completed.value = value;
        }
        return wait_result;
    }

    AlmanacRecordResult record(std::uint32_t) noexcept override
    {
        ++recordings;
        return recording;
    }

    void execute(std::uint32_t) noexcept override
    {
        ++executions;
        unsignaled = true;
    }

    bool signal(std::uint64_t value) noexcept override
    {
        ++signals;
        if (!signaling_succeeds) {
            return false;
        }
        fence_queued = value;
        unsignaled = false;
        return true;
    }

    void release() noexcept override
    {
        ++releases;
        premature_release |= !completed.device_lost && (unsignaled || completed.value < fence_queued);
        unsignaled = false;
    }

private:
    bool unsignaled = false;
};

void check_frame_resources()
{
    using Result = AlmanacFrameResult;
    FrameFixture fixture;
    FrameBackendDouble backend;
    NativeAlmanacFrameResources resources{FrameFixture::window, backend};
    require(!resources.accept_creation(fixture.creation, 0), "zero buffers admitted");
    require(!resources.accept_creation(fixture.creation, 17), "unsupported buffer count admitted");
    require(resources.accept_creation(fixture.creation, 2), "owned resources were refused");
    require(resources.draw(fixture.present, 0) == Result::skipped && backend.preparations == 0,
            "Present allocated resources");
    require(resources.prepare() && !resources.prepare() && backend.preparations == 1,
            "bound resources did not prepare exactly once");
    auto nonblocking = fixture.present;
    nonblocking.flags = 0x8;
    require(resources.draw(nonblocking, 0) == Result::skipped
            && resources.draw(fixture.present, 2) == Result::skipped && backend.recordings == 0,
            "nonblocking Present or invalid buffer reached the backend");

    backend.recording = AlmanacRecordResult::deferred;
    require(resources.draw(fixture.present, 0) == Result::skipped && backend.recordings == 1
            && backend.executions == 0 && backend.signals == 0, "pending texture submitted a frame");
    backend.recording = AlmanacRecordResult::recorded;
    require(resources.draw(fixture.present, 0) == Result::submitted && backend.fence_queued == 1,
            "buffer did not submit after its textures became ready");
    require(resources.draw(fixture.present, 0) == Result::skipped && backend.recordings == 2,
            "in-flight allocator was reused");
    require(resources.draw(fixture.present, 1) == Result::submitted && backend.fence_queued == 2,
            "free buffer was unnecessarily blocked");
    backend.completed.value = 1;
    require(resources.draw(fixture.present, 0) == Result::submitted && backend.fence_queued == 3,
            "completed buffer was not reusable");

    require(resources.begin_teardown(fixture.teardown), "owned teardown refused");
    require(!resources.try_release_retired() && backend.releases == 0, "in-flight resources were released");
    require(resources.draw(fixture.present, 1) == Result::skipped && backend.executions == 3,
            "retiring resources still accepted frames");
    fixture.advance_generation();
    require(!resources.accept_creation(fixture.creation, 2), "new generation bypassed retirement");
    backend.completed.value = 3;
    require(resources.try_release_retired() && backend.releases == 1 && !backend.premature_release,
            "completed retirement did not release");
    require(resources.accept_creation(fixture.creation, 2) && resources.prepare(),
            "reused addresses did not prepare a new private timeline");

    backend.signaling_succeeds = false;
    require(resources.draw(fixture.present, 0) == Result::submitted_without_fence,
            "failed signal hid the preceding execution");
    require(resources.draw(fixture.present, 1) == Result::skipped && backend.executions == 4,
            "a second frame was submitted after an unfenced execution");
    require(resources.begin_teardown(fixture.teardown), "unfenced frame could not begin retirement");
    require(!resources.try_release_retired() && backend.releases == 1,
            "failed recovery signal released resources");
    backend.signaling_succeeds = true;
    require(!resources.try_release_retired() && backend.fence_queued == 1 && backend.releases == 1,
            "recovery did not require a later completion observation");
    backend.completed.value = 1;
    require(resources.try_release_retired() && backend.releases == 2 && !backend.premature_release,
            "recovery fence did not release the retired resources");
}

void check_frame_failures()
{
    using Result = AlmanacFrameResult;
    FrameFixture fixture;
    FrameBackendDouble backend;
    NativeAlmanacFrameResources resources{FrameFixture::window, backend};
    backend.preparation_succeeds = false;
    require(resources.accept_creation(fixture.creation, 2) && !resources.prepare() && !resources.prepare(),
            "failed preparation was retried automatically");
    require(resources.begin_teardown(fixture.teardown) && resources.try_release_retired()
            && backend.releases == 0, "failed preparation retained resources");

    fixture.advance_generation();
    backend.preparation_succeeds = true;
    backend.recording = AlmanacRecordResult::failed;
    require(resources.accept_creation(fixture.creation, 2) && resources.prepare(), "new frame preparation failed");
    require(resources.draw(fixture.present, 0) == Result::skipped && backend.executions == 0,
            "failed recording submitted commands");
    backend.recording = AlmanacRecordResult::recorded;
    require(resources.draw(fixture.present, 0) == Result::skipped && backend.recordings == 1,
            "failed recording was treated as a deferral");
    require(resources.begin_teardown(fixture.teardown) && resources.try_release_retired()
            && backend.releases == 1, "idle resources were not released");

    fixture.advance_generation();
    backend.recording = AlmanacRecordResult::recorded;
    backend.signaling_succeeds = false;
    require(resources.accept_creation(fixture.creation, 2) && resources.prepare(), "device-loss setup failed");
    require(resources.draw(fixture.present, 0) == Result::submitted_without_fence,
            "device-loss fixture did not leave an unfenced execution");
    backend.completed.device_lost = true;
    require(resources.begin_teardown(fixture.teardown) && resources.try_release_retired()
            && backend.releases == 2 && !backend.premature_release,
            "confirmed device loss did not release resources");

    fixture.advance_generation();
    backend.signaling_succeeds = true;
    require(resources.accept_creation(fixture.creation, 2) && resources.prepare(), "active loss setup failed");
    require(resources.draw(fixture.present, 0) == Result::submitted, "active loss fixture did not submit");
    backend.completed.device_lost = true;
    require(resources.draw(fixture.present, 1) == Result::skipped && backend.releases == 3
            && backend.executions == 2, "confirmed loss during Present did not stop drawing");
    require(resources.begin_teardown(fixture.teardown) && resources.try_release_retired()
            && backend.releases == 3 && !backend.premature_release, "device loss released the same resources twice");
}

void check_resize_request_owner()
{
    FrameFixture fixture;
    NativeAlmanacFrameOwner owner{FrameFixture::window};
    std::array<std::uint8_t, 0x580> manager{};
    std::array<std::uint8_t, 8> wrappers{};
    constexpr std::uint64_t wrappers_address = 0x9000;
    put(manager, 0x578, FrameFixture::graphics_owner_address);
    put(fixture.graphics_owner, 0x338, wrappers_address);
    put(wrappers, 0, FrameFixture::wrapper_address);
    NativeAlmanacResizeRequest request{fixture.creation.frame, {0xa000, manager},
        fixture.creation.graphics_owner, {wrappers_address, wrappers}, 0x3bd52f2,
        FrameFixture::wrapper_address, 1};
    require(!owner.matches_resize_request(request), "unbound resize request admitted");
    require(owner.accept_creation(fixture.creation) && owner.matches_resize_request(request),
            "exact mode-one owner path refused");

    auto wrong = request;
    wrong.call_rva++;
    require(!owner.matches_resize_request(wrong), "another virtual call admitted as resize");
    wrong = request;
    wrong.operation = 0;
    require(!owner.matches_resize_request(wrong), "initialization mode admitted as resize");
    wrong = request;
    wrong.receiver++;
    require(!owner.matches_resize_request(wrong), "another wrapper receiver admitted");
    wrong = request;
    wrong.manager.bytes = wrong.manager.bytes.first(0x57f);
    require(!owner.matches_resize_request(wrong), "truncated manager admitted");
    wrong = request;
    wrong.graphics_owner.bytes = wrong.graphics_owner.bytes.first(0x33f);
    require(!owner.matches_resize_request(wrong), "truncated graphics owner admitted");
    wrong = request;
    wrong.wrappers.bytes = wrong.wrappers.bytes.first(7);
    require(!owner.matches_resize_request(wrong), "truncated wrapper array admitted");
    wrong = request;
    wrong.graphics_owner.address++;
    require(!owner.matches_resize_request(wrong), "replacement graphics owner admitted");
    put(manager, 0x578, FrameFixture::graphics_owner_address + 1);
    require(!owner.matches_resize_request(request), "changed manager owner link admitted");
    put(manager, 0x578, FrameFixture::graphics_owner_address);
    put(fixture.graphics_owner, 0x338, wrappers_address + 1);
    require(!owner.matches_resize_request(request), "changed wrapper array link admitted");
    put(fixture.graphics_owner, 0x338, wrappers_address);
    put(wrappers, 0, FrameFixture::wrapper_address + 1);
    require(!owner.matches_resize_request(request), "another first wrapper admitted");
    put(wrappers, 0, FrameFixture::wrapper_address);
    put(fixture.wrapper, 0x40, FrameFixture::graphics_owner_address + 1);
    require(!owner.matches_resize_request(request) && !owner.matches_present(fixture.present),
            "a recycled wrapper retained the previous graphics owner");
    put(fixture.wrapper, 0x40, FrameFixture::graphics_owner_address);
    wrong = request;
    wrong.frame.chain.generation++;
    require(!owner.matches_resize_request(wrong), "another owner generation admitted");
    wrong = request;
    wrong.frame.queue_owner.address++;
    require(!owner.matches_resize_request(wrong), "another queue owner admitted");
    require(owner.matches_resize_request(request) && owner.matches_present(fixture.present),
            "qualifying a request changed frame readiness");
    NativeAlmanacResizeBegin begin{fixture.creation.frame, 0x40f5ad0, 1, 1};
    require(owner.begin_resize(begin) && !owner.matches_resize_request(request),
            "a request entered the already resizing generation");
    put(fixture.wrapper, 0x40, FrameFixture::graphics_owner_address + 1);
    require(owner.accept_teardown(fixture.teardown) && !owner.matches_resize_request(request),
            "retired resize request admitted");
}

void check_resize_wait()
{
    for (const bool lose_signal : {false, true}) {
        FrameFixture fixture;
        FrameBackendDouble backend;
        NativeAlmanacFrameResources resources{FrameFixture::window, backend};
        require(resources.accept_creation(fixture.creation, 2) && resources.prepare(),
                "resize wait fixture could not prepare");
        backend.signaling_succeeds = !lose_signal;
        const auto expected = lose_signal ? AlmanacFrameResult::submitted_without_fence
                                          : AlmanacFrameResult::submitted;
        require(resources.draw(fixture.present, 0) == expected, "resize wait fixture did not submit");
        require(!resources.wait_for_resize(1) && backend.waits == 0,
                "a normal active frame entered retirement waiting");
        const NativeAlmanacResizeBegin begin{fixture.creation.frame, 0x40f5ad0, 1, 1};
        require(resources.begin_resize(begin) && !resources.wait_for_resize(1001) && backend.waits == 0,
                "oversized wait was allowed");
        require(!resources.wait_for_resize(0) && backend.waits == 0 && backend.releases == 0,
                "polling waited or released unfinished resources");
        backend.wait_result = AlmanacFrameWait::completed; // Deliberately false evidence.
        require(!resources.wait_for_resize(1) && backend.releases == 0 && !backend.premature_release,
                "backend wait status replaced actual completion");
        if (lose_signal) {
            require(backend.waits == 0, "unfenced work entered a completion wait");
            backend.signaling_succeeds = true;
        } else {
            require(backend.waits == 1 && backend.wait_target == 1, "wrong frame fence target was waited");
        }
        backend.finish_wait = true;
        require(resources.wait_for_resize(1) && backend.wait_target == 1 && backend.releases == 1
                && !backend.premature_release && resources.wait_for_resize(0),
                "completed recovery/frame marker did not retire safely");
        require(resources.draw(fixture.present, 1) == AlmanacFrameResult::skipped
                && resources.observe_resize_call({0x40f5bb0, FrameFixture::chain4, 1}),
                "native call was not qualified after old references retired");
        require(resources.begin_teardown(fixture.teardown) && resources.try_release_retired(),
                "resize wait fixture did not finish teardown");
    }
}

void check_resize_generation()
{
    using Result = AlmanacFrameResult;
    FrameFixture fixture;
    FrameBackendDouble backend;
    NativeAlmanacFrameResources resources{FrameFixture::window, backend};
    require(resources.accept_creation(fixture.creation, 2) && resources.prepare()
            && resources.draw(fixture.present, 0) == Result::submitted, "resize fixture could not submit its first frame");
    const auto stale = fixture.present;
    NativeAlmanacResizeBegin begin{fixture.creation.frame, 0x40f5ad0, 0, 1};
    require(!resources.begin_resize(begin), "the wrapper's non-resize branch retired resources");
    begin.operation = 1;
    require(resources.begin_resize(begin) && !resources.ready()
            && resources.draw(fixture.present, 1) == Result::skipped, "resize did not suspend the active generation");
    NativeAlmanacResizeDispatch call{0x40f5bb0, FrameFixture::chain4, 1};
    require(!resources.observe_resize_call(call) && !resources.try_release_retired(),
            "unfinished resources were eligible at the native resize call");
    backend.completed.value = 1;
    require(resources.try_release_retired() && backend.releases == 1 && !backend.premature_release
            && !resources.observe_resize_call(call), "late retirement retroactively qualified the resize");
    fixture.advance_generation();
    NativeAlmanacResizeEnd end{fixture.creation.frame, 0x40f5bb3, 0x40f5d2f, 0, FrameFixture::chain4, 1};
    require(!resources.accept_resize(end, 2), "an unsafe resize result re-enabled the overlay");

    begin.sequence = 2;
    require(resources.begin_resize(begin) && resources.try_release_retired(), "a later resize could not retry");
    auto wrong_call = call;
    wrong_call.sequence = 2;
    wrong_call.call_rva = 0x40f680d;
    require(!resources.observe_resize_call(wrong_call), "teardown ResizeBuffers was treated as ordinary resize");
    call.sequence = 2;
    require(resources.observe_resize_call(call) && !resources.observe_resize_call(call),
            "the exact ordinary resize call was not admitted once");
    end.sequence = 2;
    end.dxgi_result = -1;
    require(!resources.accept_resize(end, 2), "a failed native HRESULT re-enabled drawing");
    end.dxgi_result = 0;
    require(!resources.accept_resize(end, 2), "a duplicate success promoted a failed attempt");

    begin.sequence = 3;
    call.sequence = 3;
    require(resources.begin_resize(begin) && resources.try_release_retired()
            && resources.observe_resize_call(call), "a qualified replacement attempt could not start");
    auto wrong_end = end;
    wrong_end.sequence = 3;
    wrong_end.receiver = FrameFixture::chain1;
    require(!resources.accept_resize(wrong_end, 2), "a different COM receiver completed the resize");
    end.sequence = 3;
    require(!resources.accept_resize(end, 17) && resources.accept_resize(end, 2)
            && resources.draw(fixture.present, 0) == Result::skipped,
            "successful resize accepted invalid dimensions or allocated on Present");
    require(resources.prepare() && resources.draw(stale, 0) == Result::skipped
            && resources.draw(fixture.present, 0) == Result::submitted
            && backend.preparations == 2 && backend.fence_queued == 1,
            "the same chain did not start a fresh per-buffer fence generation");
    require(resources.begin_teardown(fixture.teardown), "replacement generation could not tear down");
    backend.completed.value = 1;
    require(resources.try_release_retired() && backend.releases == 2 && !backend.premature_release,
            "replacement generation did not retire");
}

}  // namespace

int main()
try {
    check_frame_owner();
    check_frame_resources();
    check_frame_failures();
    check_resize_request_owner();
    check_resize_generation();
    check_resize_wait();
    std::cout << "Verified direct Almanac creation, Present ownership, fences, swap-chain resize and retirement\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
