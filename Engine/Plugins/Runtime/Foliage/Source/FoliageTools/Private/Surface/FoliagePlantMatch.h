#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Optional.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Surface/FoliageSurfaceItem.h>

namespace rocks {

// item을 보이는 식생이다. 식생이 아니면 비움이다. 메시가 여럿인 식생은 어느 메시에 닿아도 같은
// 답이다. foliage는 null이어도 된다.
inline Optional<FoliageInstanceKey> FoliagePlantAt(const FoliageWorldSubsystem* foliage,
                                                   const FoliageSurfaceItem& item) noexcept {
    const auto place = foliage != nullptr ? foliage->FindInstance(item.component, item.item)
                                          : Optional<FoliageInstancePlace>();
    return place ? Optional<FoliageInstanceKey>(
                       FoliageInstanceKey{place->cell, place->block, place->id})
                 : Optional<FoliageInstanceKey>();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
