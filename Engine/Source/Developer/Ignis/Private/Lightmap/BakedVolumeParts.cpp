#include "../IgnisAllocator.h"

#include <Ignis/BakedVolumeParts.h>

namespace rocks {

BakedVolumePart::BakedVolumePart() noexcept
    : brickCells(detail::IgnisAllocator()), ambientVector(detail::IgnisAllocator()),
      shCoefficients{
          Array<uint8>(detail::IgnisAllocator()), Array<uint8>(detail::IgnisAllocator()),
          Array<uint8>(detail::IgnisAllocator()), Array<uint8>(detail::IgnisAllocator()),
          Array<uint8>(detail::IgnisAllocator()), Array<uint8>(detail::IgnisAllocator())},
      skyBentNormal(detail::IgnisAllocator()), directionalLightShadowing(detail::IgnisAllocator()) {
}

uint64 BakedVolumePart::LayerBytes() const noexcept {
    uint64 bytes = uint64{ambientVector.Size()} + skyBentNormal.Size();
    bytes += directionalLightShadowing.Size();
    for (const Array<uint8>& layer : shCoefficients) {
        bytes += layer.Size();
    }

    return bytes;
}

BakedVolumeParts::BakedVolumeParts() noexcept
    : mainIndirection(detail::IgnisAllocator()), parts(detail::IgnisAllocator()) {
}

} // namespace rocks
