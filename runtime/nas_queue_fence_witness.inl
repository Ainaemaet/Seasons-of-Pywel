// Only the existing, retained Pywel probe fence is sampled. Stock queue
// methods and the renderer initialization path are kept as in the rollback.
template<std::size_t N>
void refresh_witness(unsigned short code, const std::array<std::uint64_t, N>& values) noexcept {
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route, code, values, 0,
        GetTickCount64(), GetCurrentThreadId());
}

struct WitnessCut {
    QueueState* queue{};
    ID3D12Fence* fence{};
    std::uint64_t epoch{}, serial{}, target{}, timeout_tick{};
    unsigned poll{};
};
WitnessCut witness_cut; // Under submission_mutex.
std::array<std::uint64_t, 4> sampled_revisions{};
std::size_t sampled_count{};
std::uint64_t next_cut{};

void record_queue_cut(std::span<QueueState* const> participating, QueueState* blocking,
                      std::uint64_t epoch, std::uintptr_t resource, std::uint64_t started) noexcept {
    if (blocking->probed_epoch != epoch ||
        blocking->fence->lpVtbl->GetCompletedValue(blocking->fence.get()) >= blocking->next)
        return;
    std::uint64_t revision;
    {
        const std::unique_lock publication(epoch_mutex, std::try_to_lock);
        if (!publication.owns_lock() || epoch != wanted_epoch.load())
            return;
        revision = wanted_calendar_revision;
    }
    if (witness_cut.queue || sampled_count == sampled_revisions.size()
        || std::find(sampled_revisions.begin(), sampled_revisions.begin() + sampled_count, revision)
            != sampled_revisions.begin() + sampled_count)
        return;
    sampled_revisions[sampled_count++] = revision;
    const auto now = GetTickCount64();
    witness_cut = {blocking, blocking->fence.get(), epoch, ++next_cut, blocking->next, now, 0};
    for (auto* slot : participating) {
        auto* q = slot->queue.get();
        D3D12_COMMAND_QUEUE_DESC desc{};
        q->lpVtbl->GetDesc(q, &desc);
        const std::array<std::uint64_t, 14> values{epoch, witness_cut.serial, revision, resource,
            reinterpret_cast<std::uintptr_t>(q), reinterpret_cast<std::uintptr_t>(slot->fence.get()),
            static_cast<unsigned>(slot - queues.data()), static_cast<unsigned>(desc.Type), slot->native_consumer,
            slot->next, slot->fence->lpVtbl->GetCompletedValue(slot->fence.get()), now - started, slot == blocking,
            slot->executed_batches};
        refresh_witness(12, values);
    }
}

void poll_queue_cut(std::uint64_t current_epoch) noexcept {
    if (!witness_cut.queue)
        return;
    auto& cut = witness_cut;
    const auto elapsed = GetTickCount64() - cut.timeout_tick;
    const bool replaced = cut.epoch != current_epoch || cut.fence != cut.queue->fence.get();
    const auto completed_value = replaced ? 0 : cut.fence->lpVtbl->GetCompletedValue(cut.fence);
    // Capture the first following Present and one final observation. The
    // original target is kept even if the normal drain signals later targets.
    const unsigned state = replaced ? 4 : completed_value == UINT64_MAX ? 3
        : completed_value >= cut.target ? 1 : elapsed >= 1500 ? 2 : 0;
    if (!cut.poll || state) {
        const std::array<std::uint64_t, 10> values{cut.epoch, cut.serial, cut.poll ? 2u : 1u,
            reinterpret_cast<std::uintptr_t>(cut.queue->queue.get()), reinterpret_cast<std::uintptr_t>(cut.fence),
            cut.target, completed_value, elapsed, state, cut.queue->executed_batches};
        refresh_witness(13, values);
    }
    cut.poll = 1;
    if (state)
        cut = {};
}
