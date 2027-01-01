#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PlantGraphTools/Distribution/PlantGraftPaletteItem.h>

namespace rocks::plant {

// 붙일 작은 나무의 목록이다(Docs/Design/Foliage 17.17절). Graft Palette 노드가 낸다. 잇지 않은 줄은
// 없다.
struct PlantGraftPalette {
    explicit PlantGraftPalette(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<PlantGraftPaletteItem> items;
};

} // namespace rocks::plant
