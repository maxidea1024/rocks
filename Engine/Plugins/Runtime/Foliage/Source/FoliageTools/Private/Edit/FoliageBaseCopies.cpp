// 복제한 바닥에 식생을 복사하기(Docs/Design/Foliage 12.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Surface/FoliageBaseNumber.h"
#include "FoliageBaseMotion.h"
#include "FoliageEditState.h"

#include <Core/Move.h>
#include <Core/Optional.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Surface/FoliageSurfaceBase.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 칸의 묶음 block에서 바닥이 row인 식생을 out에 담는다.
Result<void> ReadFoliageOnBase(World& world, const FoliageRowKey& row, uint32 block,
                               Array<FoliageInstance>& out) noexcept {
    out.Clear();
    return world.With<FoliageCellComponent>(
        row.cell, [&](const FoliageCellComponent& cell) noexcept -> Result<void> {
            for (const FoliageInstance& instance : cell.Blocks()[block].instances) {
                if (instance.base != row.row) {
                    continue;
                }

                if (auto pushed = out.TryPushBack(instance); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
}

} // namespace

Result<void> FoliageEditState::CopyBases(Span<const FoliageBaseCopy> copies) noexcept {
    using Out = Result<void>;
    for (const FoliageBaseCopy& copy : copies) {
        auto cell = FindOrReadCell(copy.row.cell);
        if (!cell) {
            return Out::Failure(cell.Error());
        }

        const Optional<Transform> stored = StoredBasePlace(copy.row);
        FoliageSurfaceBase base;
        base.component = copy.component;
        const bool isPlaced = static_cast<bool>(world.With<SceneComponent>(
            copy.component, [&base](const SceneComponent& component) noexcept {
                base.worldTransform = component.WorldTransformOrComponents();
            }));
        if (cell.Value() == cells.Size() || !cells[cell.Value()].canEdit || !stored || !isPlaced ||
            !CanMoveWithFoliageBase(*stored, base.worldTransform)) {
            continue;
        }

        if (auto copied = CopyBase(cell.Value(), copy.row.row, *stored, base); !copied) {
            return copied;
        }
    }

    SortTargets();
    return Out::Success();
}

Result<void> FoliageEditState::CopyBase(usize cell, uint32 row, const Transform& before,
                                        const FoliageSurfaceBase& base) noexcept {
    using Out = Result<void>;
    const ObjectHandle component = cells[cell].component;
    usize blocks = 0;
    auto counted = world.With<FoliageCellComponent>(
        component,
        [&](const FoliageCellComponent& value) noexcept { blocks = value.Blocks().Size(); });
    if (!counted) {
        return counted;
    }

    // 식생이 하나도 없는 바닥에는 줄을 더하지 않는다.
    Optional<uint32> number;
    Array<FoliageInstance> plants(FoliageAllocator());
    for (usize index = 0; index < blocks; ++index) {
        const uint32 block = static_cast<uint32>(index);
        if (auto read = ReadFoliageOnBase(world, FoliageRowKey{component, row}, block, plants);
            !read) {
            return read;
        }

        if (plants.IsEmpty()) {
            continue;
        }

        if (!number) {
            auto added = FindOrAddFoliageBase(world, component, cells[cell].level, base);
            if (!added) {
                return Out::Failure(added.Error());
            }

            number = added.Value();
        }

        TypeId actorClass{};
        for (FoliageInstance& plant : plants) {
            if (actorClass == TypeId{}) {
                actorClass = ActorClassOf(FoliageInstanceKey{component, block, plant.id});
            }

            auto placed =
                MovedWithFoliageBase(plant, cells[cell].place, before, base.worldTransform);
            if (!placed) {
                return Out::Failure(placed.Error());
            }

            plant = placed.Value();
            plant.base = *number;
        }

        isChanged = true;
        if (auto added = edits.Add(component, block, plants.View(), actorClass); !added) {
            return added;
        }

        for (const FoliageInstance& plant : plants) {
            Target target;
            target.cell = cell;
            target.key = FoliageInstanceKey{component, block, plant.id};
            target.original = target.key;
            target.before = plant;
            target.now = plant;
            target.actorClass = actorClass;
            target.isCopy = true;
            if (auto pushed = targets.TryPushBack(target); !pushed) {
                return pushed;
            }

            if (auto known = keys.Add(target.key); !known) {
                return Out::Failure(known.Error());
            }
        }
    }

    return Out::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
