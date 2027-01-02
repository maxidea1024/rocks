#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PlantGraph/Distribution/PlantPaletteEntry.h>

namespace rocks::plant {

// 놓을 메시의 목록이다(Docs/Design/Foliage 17.11절). Foliage Palette 노드가 낸다. 가리개가 아닌
// 항목은 모두 메시가 있다.
struct PlantPalette {
    explicit PlantPalette(Allocator& allocator) noexcept : entries(allocator) {
    }

    // 가리개가 아닌 항목이 있는지다.
    bool HasMesh() const noexcept {
        for (const PlantPaletteEntry& entry : entries) {
            if (!entry.isMask) {
                return true;
            }
        }

        return false;
    }

    Array<PlantPaletteEntry> entries;
};

} // namespace rocks::plant
