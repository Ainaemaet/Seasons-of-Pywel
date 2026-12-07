#pragma once

#include "d3d12_almanac_backend.hpp"

#include <memory>

namespace pywel::menu::d3d12 {

struct ReleaseCom {
    template<class Interface>
    void operator()(Interface* object) const noexcept
    {
        object->lpVtbl->Release(object);
    }
};

template<class Interface>
using ComOwner = std::unique_ptr<Interface, ReleaseCom>;

template<class Interface, class Acquire>
ComOwner<Interface> acquire_com(Acquire acquire) noexcept
{
    Interface* object = nullptr;
    const auto result = acquire(reinterpret_cast<void**>(&object));
    ComOwner<Interface> owned{object};
    if (FAILED(result)) {
        return {};
    }
    return owned;
}

template<class Interface>
ComOwner<ID3D12Device> device_of(Interface* object) noexcept
{
    return acquire_com<ID3D12Device>([&](void** output) {
        return object->lpVtbl->GetDevice(object, IID_ID3D12Device, output);
    });
}

template<class Interface>
ComOwner<IUnknown> identity_of(Interface* device) noexcept
{
    return acquire_com<IUnknown>([&](void** output) {
        return device->lpVtbl->QueryInterface(device, IID_IUnknown, output);
    });
}

inline ComOwner<IUnknown> native_identity_of(ID3D12Device* device, AlmanacNativeInterface unwrap) noexcept
{
    void* result = nullptr;
    if (unwrap(device, &result) != 0 || !result) {
        return {};
    }
    const ComOwner<IUnknown> native{static_cast<IUnknown*>(result)};
    return identity_of(native.get());
}

inline ComOwner<IUnknown> shared_device_identity(ID3D12Device* queue, ID3D12Device* chain,
                                                 AlmanacNativeInterface unwrap) noexcept
{
    if (!queue || !chain) {
        return {};
    }
    auto queue_identity = identity_of(queue);
    const auto chain_identity = identity_of(chain);
    if (queue_identity && queue_identity.get() == chain_identity.get()) {
        return queue_identity;
    }
    if (!unwrap) {
        return {};
    }

    // Queue and chain can expose different proxy layers of the same device.
    // Compare the canonical COM identities again after Streamline unwraps them.
    auto native_queue = native_identity_of(queue, unwrap);
    const auto native_chain = native_identity_of(chain, unwrap);
    if (!native_queue || native_queue.get() != native_chain.get()) {
        return {};
    }
    return native_queue;
}

}  // namespace pywel::menu::d3d12
