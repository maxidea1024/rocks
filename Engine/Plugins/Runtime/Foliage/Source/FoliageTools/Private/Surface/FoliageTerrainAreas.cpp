#include "FoliageTerrainAreas.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageTerrainGround.h"

#include <Core/Move.h>

namespace rocks {

Result<FoliageTerrainAreas>
FoliageTerrainAreas::Make(const FoliageTerrainGround& ground,
                          Span<const TerrainHeightsArea> areas) noexcept {
    using Out = Result<FoliageTerrainAreas>;
    FoliageTerrainAreas made;
    for (const TerrainHeightsArea& area : areas) {
        const TerrainHeightsArea wide{IntVec2{area.min.x - 1, area.min.y - 1},
                                      IntVec2{area.max.x + 1, area.max.y + 1}};
        const IntVec2 first = ground.KeyAt(Vec3d(wide.min.x, wide.min.y, 0.0));
        const IntVec2 last = ground.KeyAt(Vec3d(wide.max.x, wide.max.y, 0.0));
        for (int32 y = first.y; y <= last.y; ++y) {
            for (int32 x = first.x; x <= last.x; ++x) {
                const uint64 number = KeyNumber(IntVec2{x, y});
                Item item{wide};
                usize* const known = made.firsts_.Find(number);
                item.next = known != nullptr ? *known : NoItem;
                if (auto pushed = made.items_.TryPushBack(item); !pushed) {
                    return Out::Failure(pushed.Error());
                }

                if (known != nullptr) {
                    *known = made.items_.Size() - 1;
                    continue;
                }

                if (auto added = made.firsts_.Insert(number, made.items_.Size() - 1); !added) {
                    return Out::Failure(added.Error());
                }
            }
        }
    }

    return Out::Success(Move(made));
}

bool FoliageTerrainAreas::Contains(const FoliageTerrainGround& ground,
                                   const Vec3d& local) const noexcept {
    const usize* const first = firsts_.Find(KeyNumber(ground.KeyAt(local)));
    for (usize index = first != nullptr ? *first : NoItem; index != NoItem;
         index = items_[index].next) {
        const TerrainHeightsArea& area = items_[index].area;
        if (local.x >= area.min.x && local.x <= area.max.x && local.y >= area.min.y &&
            local.y <= area.max.y) {
            return true;
        }
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
