#pragma once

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

inline ComOwner<IUnknown> identity_of(ID3D12Device* device) noexcept
{
    return acquire_com<IUnknown>([&](void** output) {
        return device->lpVtbl->QueryInterface(device, IID_IUnknown, output);
    });
}

}  // namespace pywel::menu::d3d12
