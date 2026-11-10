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

}  // namespace pywel::menu::d3d12
