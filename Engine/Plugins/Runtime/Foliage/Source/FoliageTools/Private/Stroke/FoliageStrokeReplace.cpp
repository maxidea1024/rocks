// 볼륨의 식생을 차이만큼 바꾸기(Docs/Design/Foliage 13.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellTable.h"
#include "../Surface/FoliageBaseNumbers.h"
#include "FoliageStrokeState.h"

#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Spawn/FoliageSpawnDifference.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 볼륨이 한 칸에 심는 한 종류다.
struct FoliageSpawnGroupKey {
    ObjectHandle cell;
    uint32 volume = 0;
    uint32 type = 0;

    bool operator==(const FoliageSpawnGroupKey&) const noexcept = default;
};

struct FoliageSpawnGroupKeyHash {
    uint64 operator()(const FoliageSpawnGroupKey& key) const noexcept {
        return HashCombine(Hash<ObjectHandle>{}(key.cell),
                           (static_cast<uint64>(key.volume) << 32) | key.type);
    }
};

struct FoliageSpawnGroup {
    FoliageSpawnGroupKey key;
    Vec3d origin{};
    uint32 block = 0;
    // 칸의 볼륨 표의 번호다.
    uint32 row = 0;
    Array<FoliageInstance> plants{FoliageAllocator()};
};

// key의 묶음을 준비한다: 칸에 종류와 볼륨의 줄을 만든다. level은 칸의 Level이다.
Result<FoliageSpawnGroup> OpenFoliageSpawnGroup(World& world, const FoliageSpawnGroupKey& key,
                                                const FoliageSpawnedVolume& volume,
                                                ObjectHandle level) noexcept {
    using Out = Result<FoliageSpawnGroup>;
    auto ref = world.MakeEntityRef(FoliageAllocator(), volume.volume, level);
    if (!ref) {
        return Out::Failure(ref.Error());
    }

    SoftEntityId owner(FoliageAllocator());
    if (auto assigned = owner.Assign(ref.Value()); !assigned) {
        return Out::Failure(assigned.Error());
    }

    FoliageSpawnGroup group;
    group.key = key;
    auto opened = world.With<FoliageCellComponent>(
        key.cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            auto block = component.FindOrAddType(volume.types[key.type].Type());
            if (!block) {
                return Result<void>::Failure(block.Error());
            }

            auto row = component.FindOrAddVolume(owner);
            if (!row) {
                return Result<void>::Failure(row.Error());
            }

            group.block = block.Value();
            group.row = row.Value();
            group.origin = component.WorldTransformOrComponents().translation;
            return Result<void>::Success();
        });
    return opened ? Out::Success(Move(group)) : Out::Failure(opened.Error());
}

} // namespace

Result<FoliageStrokeOutcome>
FoliageStroke::State::Replace(Span<const FoliageSpawnedVolume> volumes,
                              const FoliageSpawnDifference& difference) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    for (const FoliageSpawnDifference::Addition& addition : difference.added) {
        if (addition.volume >= volumes.Size() ||
            addition.plant >= volumes[addition.volume].plants.Size() ||
            volumes[addition.volume].plants[addition.plant].type >=
                volumes[addition.volume].types.Size()) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }
    }

    FoliageStrokeOutcome outcome;
    if (auto removed = RemoveAll(difference.removed.View()); !removed) {
        return Out::Failure(removed.Error());
    }

    outcome.removed = difference.removed.Size();
    FoliageCellTable table(world);
    FoliageBaseNumbers numbers(world);
    Array<FoliageSpawnGroup> groups(FoliageAllocator());
    HashMap<FoliageSpawnGroupKey, uint32, FoliageSpawnGroupKeyHash> known(FoliageAllocator());
    for (const FoliageSpawnDifference::Addition& addition : difference.added) {
        const FoliageSpawnedVolume& volume = volumes[addition.volume];
        const FoliageSpawnedPlant& source = volume.plants[addition.plant];
        auto cell = CellAt(source.level, source.position, &table);
        if (!cell) {
            return Out::Failure(cell.Error());
        }

        const FoliageSpawnGroupKey key{cell.Value(), addition.volume, source.type};
        const uint32* at = known.Find(key);
        if (at == nullptr) {
            auto group = OpenFoliageSpawnGroup(world, key, volume, source.level);
            if (!group) {
                return Out::Failure(group.Error());
            }

            if (auto pushed = groups.TryPushBack(Move(group.Value())); !pushed) {
                return Out::Failure(pushed.Error());
            }

            auto added = known.Insert(key, static_cast<uint32>(groups.Size() - 1));
            if (!added) {
                return Out::Failure(added.Error());
            }

            at = known.Find(key);
        }

        FoliageSpawnGroup& group = groups[*at];
        auto base = numbers.FindOrAdd(key.cell, source.level, source.base);
        if (!base) {
            return Out::Failure(base.Error());
        }

        FoliageInstance plant = source.plant;
        plant.id = 0;
        plant.position = Vector3<float>(source.position - group.origin);
        plant.base = base.Value();
        plant.volume = group.row;
        if (auto pushed = group.plants.TryPushBack(plant); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    for (FoliageSpawnGroup& group : groups) {
        const FoliagePaintType& type = volumes[group.key.volume].types[group.key.type];
        if (auto added =
                edits.Add(group.key.cell, group.block, group.plants.View(), type.ActorClass());
            !added) {
            return Out::Failure(added.Error());
        }

        outcome.added += group.plants.Size();
    }

    return Out::Success(outcome);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
