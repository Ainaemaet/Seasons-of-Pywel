#pragma once

namespace pywel {

// Prepares and releases the two private PAMI references only. Scene creation
// and replacement have a separate native ownership contract.
bool install_nas_water_donors() noexcept;

}  // namespace pywel
