#pragma once

namespace pywel {

class NasWaterResources;

// Called by the startup owner after preparation, outside DLL attachment.
// The catalog is process-owned after activation. The exact native reader or
// the pinned DMM reader may precede these forwarders.
enum class NasWaterDmm { absent, expected, wait_for_publication };
bool install_nas_water_reader(const NasWaterResources& resources, NasWaterDmm dmm = NasWaterDmm::absent);
bool activate_nas_water_reader() noexcept;
// Startup may restore the stock slots before any private handle is issued.
bool restore_unpublished_nas_water_reader() noexcept;
bool nas_water_reader_prepared() noexcept;
enum class NasWaterReaderProgress { ready, waiting_for_dmm, refused, lost };
// Called once before queue registration, then only from verified game updates.
NasWaterReaderProgress advance_nas_water_reader() noexcept;
// Rechecks all published slots before handing the catalog to a native owner.
const NasWaterResources* current_nas_water_resources() noexcept;
const NasWaterResources* published_climate_catalog() noexcept;

}  // namespace pywel
