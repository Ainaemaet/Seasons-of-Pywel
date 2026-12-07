#pragma once

#include "native_nas_water_scene.hpp"

namespace pywel {

enum class NasCurtainLayer : unsigned { original, flowing, frozen };

class NasEffectPlayback {
public:
    bool has_stop() const noexcept { return command_.has_value(); }
    bool restore_ready(const NativeNasCurtainInstance& instance) const noexcept
    {
        return command_ && command_->restoring && command_->matches(instance) && instance.usable;
    }

    template<class Read, class Set>
    bool park(const NativeNasCurtainInstance& instance, Read read, Set set)
    {
        // A qualified Scene can keep its Effect while the native instance changes.
        if (command_ && !command_->matches(instance)) command_.reset();
        if (command_ && command_->restoring) {
            if (!instance.usable) return false;
            command_.reset();
        }
        if (!instance.enabled) return !command_ || command_->observe(instance);
        if (!command_ && instance.usable && set(instance, false)) {
            command_ = Stop{instance.instance, instance.identity, instance.resource};
            if (const auto after = read()) command_->observe(*after);
        }
        return false;
    }

    template<class Set>
    bool resume(const NativeNasCurtainInstance& instance, Set set)
    {
        if (!instance.usable) {
            if (!instance.enabled && command_ && !command_->restoring
                && command_->matches(instance) && set(instance, true)) command_->restoring = true;
            return false;
        }
        command_.reset();
        return true;
    }

    // An owned restore is pending until the current emitter is usable.
    // Identity changes invalidate the receipt without starting the newcomer.
    template<class Read, class Set>
    bool reconcile_owned(const NativeNasCurtainInstance& instance, bool frozen, Read read, Set set)
    {
        if (frozen) return park(instance, read, set);
        if (command_ && !command_->matches(instance)) command_.reset();
        return !command_ || resume(instance, set);
    }

private:
    struct Stop {
        std::uintptr_t instance;
        std::uint64_t identity;
        std::uintptr_t resource;
        bool pending = false;
        bool restoring = false;

        bool matches(const NativeNasCurtainInstance& sample) const noexcept
        {
            return sample.instance == instance && sample.identity == identity && sample.resource == resource;
        }

        bool observe(const NativeNasCurtainInstance& sample) noexcept
        {
            if (sample.enabled || !matches(sample)) return false;
            const bool timing = (sample.flags & 0x100) != 0;
            const bool stopped = (sample.flags & 0x400) != 0;
            pending = pending || (timing && !stopped);
            return pending && timing && stopped && !(sample.flags & 2);
        }
    };

    std::optional<Stop> command_;
};

// Lip Effects are separate children of the collection. The curtain Scene can
// retire while an owned lip Stop still needs to be restored on thaw.
class NasLipPlayback {
public:
    std::array<NasEffectPlayback, 2>& for_collection(const water_pami::Phase& phase,
                                                    std::uintptr_t collection) noexcept
    {
        if (!phase_.Same(phase) || collection_ != collection) {
            slots_ = {};
            phase_ = phase;
            collection_ = collection;
        }
        return slots_;
    }

private:
    water_pami::Phase phase_{};
    std::uintptr_t collection_ = 0;
    std::array<NasEffectPlayback, 2> slots_{};
};

class NasCurtainVisibility {
public:
    void clear_layer(NasCurtainLayer layer) noexcept { playback_[static_cast<unsigned>(layer)] = {}; }

    // A streamed-out original cannot keep its replacements playing. Record
    // ownership of the exact Stop so a later visit can resume the same emitter.
    template<class Read, class Set>
    bool park(NasCurtainLayer layer, Read read, Set set)
    {
        if (layer == NasCurtainLayer::original) return false;
        const auto current = read(layer);
        return current && stop(layer, *current, read, set);
    }

    // A detached replacement may have left the original stopped. Restore
    // only our own original while there is no usable alternate curtain.
    template<class Read, class Set>
    bool ready_for_replacement(NasCurtainLayer desired, Read read, Set set)
    {
        const auto alternate = read(desired == NasCurtainLayer::frozen
            ? NasCurtainLayer::flowing : NasCurtainLayer::frozen);
        return (alternate && alternate->usable) || resume(NasCurtainLayer::original, read, set);
    }

    // The caller resolves each layer under its current owner. A missing
    // existing layer is still pending. Only a newly selected, usable emitter
    // permits another layer to be stopped.
    template<class Read, class Set>
    bool advance(NasCurtainLayer desired, const std::array<bool, 3>& exists, Read read, Set set)
    {
        const auto selected = static_cast<unsigned>(desired);
        if (selected >= exists.size() || !exists[selected]) return false;
        if (!resume(desired, read, set)) return false;
        bool applied = true;
        for (unsigned i = 0; i < exists.size(); ++i) {
            if (i == selected || !exists[i]) continue;
            const auto layer = static_cast<NasCurtainLayer>(i);
            const auto old = read(layer);
            if (!old || !stop(layer, *old, read, set)) applied = false;
        }
        return applied;
    }

private:
    template<class Read, class Set>
    bool resume(NasCurtainLayer layer, Read& read, Set& set)
    {
        const auto current = read(layer);
        return current && playback_[static_cast<unsigned>(layer)].resume(*current,
            [&](const auto& instance, bool enabled) { return set(layer, instance, enabled); });
    }

    template<class Read, class Set>
    bool stop(NasCurtainLayer layer, const NativeNasCurtainInstance& instance, Read& read, Set& set)
    {
        return playback_[static_cast<unsigned>(layer)].park(instance, [&] { return read(layer); },
            [&](const auto& current, bool enabled) { return set(layer, current, enabled); });
    }

    std::array<NasEffectPlayback, 3> playback_{};
};

}  // namespace pywel
