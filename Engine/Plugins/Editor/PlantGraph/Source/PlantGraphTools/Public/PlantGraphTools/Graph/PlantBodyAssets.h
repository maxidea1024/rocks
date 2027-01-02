#pragma once

#include <Core/Memory/SharedPtr.h>
#include <PlantGraphTools/Body/PlantBodyBuilding.h>

namespace rocks::plant {

// Mesh Builder의 설정이 가리키는 에셋의 내용이다(Docs/Design/Foliage 20.4절).
struct PlantBodyAssets {
    PlantBodySurface Surface() const noexcept {
        return {.shape = shape.Get(), .heights = heights.Get(), .sheet = sheet.Get()};
    }

    SharedPtr<const PlantProfileShape> shape;
    SharedPtr<const PlantHeightMap> heights;
    SharedPtr<const PlantBarkSheet> sheet;
};

} // namespace rocks::plant
