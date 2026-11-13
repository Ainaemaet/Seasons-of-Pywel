#pragma once
#include "d3d12_almanac_geometry.hpp"

namespace pywel::menu {
class AlmanacWindowInput;

class AlmanacBook {
public:
    AlmanacBook(void* module, AlmanacWindowInput& input) noexcept;
    ~AlmanacBook();
    bool prepare(ID3D12Device& device, ID3D12CommandQueue& queue, AlmanacNativeInterface unwrap,
                 const AlmanacGeometryBytecode& shaders) noexcept;
    AlmanacRecordResult draw(const AlmanacD3D12Target& target, std::uint32_t color_space) noexcept;
    void release() noexcept;
private:
#ifdef PYWEL_ALMANAC_BOOK_REPLAY
    friend int replay_almanac_book(const wchar_t* path);
#endif
    struct View;
    struct Resources;
    void* module_;
    AlmanacWindowInput& input_;
    std::unique_ptr<View> view_;
    std::unique_ptr<Resources> render_;
};
}  // namespace pywel::menu
