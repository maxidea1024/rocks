#include "../IgnisAllocator.h"

#include <Ignis/BakeExtractResult.h>

namespace rocks {

BakeExtractResult::BakeExtractResult() noexcept
    : scene(detail::IgnisAllocator()), diagnostics(detail::IgnisAllocator()),
      instanceLevels(detail::IgnisAllocator()), instanceOwners(detail::IgnisAllocator()),
      lightLevels(detail::IgnisAllocator()), volumeLevels(detail::IgnisAllocator()),
      instanceFingerprints(detail::IgnisAllocator()), lightFingerprints(detail::IgnisAllocator()),
      levelFingerprints(detail::IgnisAllocator()), bakedObjects(detail::IgnisAllocator()),
      allocationObjects(detail::IgnisAllocator()), allocationGroups(detail::IgnisAllocator()),
      bakedLevels(detail::IgnisAllocator()), bakedLevelInstances(detail::IgnisAllocator()),
      publishLevels(detail::IgnisAllocator()), levels(detail::IgnisAllocator()),
      lightmapMeshes(detail::IgnisAllocator()) {
}

} // namespace rocks
