// 고친 식생을 자리에 맞는 칸으로 옮기기(Docs/Design/Foliage 11.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageEditState.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/World.h>

namespace rocks {

namespace {

// from의 바닥 number와 같은 바닥의 to에서의 번호다. 저장된 변환까지 그대로 복사한다. 지금 변환을
// 적으면 바닥이 움직인 것을 맞출 때 틀린 만큼 옮긴다. 둘 다 같은 Level의 칸이다.
Result<uint32> CopyFoliageBase(World& world, ObjectHandle from, uint32 number,
                               ObjectHandle to) noexcept {
    using Out = Result<uint32>;
    FoliageBaseRef base(FoliageAllocator());
    auto read = world.With<FoliageCellComponent>(
        from, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            if (number >= component.Bases().Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const FoliageBaseRef& source = component.Bases()[number];
            base.component.entity = source.component.entity;
            base.worldTransform = source.worldTransform;
            return base.component.subPath.TryAssign(source.component.subPath.View());
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    return world.With<FoliageCellComponent>(to, [&base](FoliageCellComponent& component) noexcept {
        return component.FindOrAddBase(base);
    });
}

// from의 볼륨 number와 같은 볼륨의 to에서의 번호다. 지운 볼륨이면 NoVolume이다. 둘 다 같은 Level의
// 칸이다.
Result<uint32> CopyFoliageVolumeRow(World& world, ObjectHandle from, uint32 number,
                                    ObjectHandle to) noexcept {
    using Out = Result<uint32>;
    SoftEntityId volume(FoliageAllocator());
    auto read = world.With<FoliageCellComponent>(
        from, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            if (number >= component.Volumes().Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const SoftEntityId& source = component.Volumes()[number];
            volume.entity = source.entity;
            return volume.subPath.TryAssign(source.subPath.View());
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    if (volume.IsNull()) {
        return Out::Success(FoliageInstance::NoVolume);
    }

    return world.With<FoliageCellComponent>(to,
                                            [&volume](FoliageCellComponent& component) noexcept {
                                                return component.FindOrAddVolume(volume);
                                            });
}

// from의 묶음 block과 같은 종류의 to에서의 묶음이다.
Result<uint32> CopyFoliageBlockType(World& world, ObjectHandle from, uint32 block,
                                    ObjectHandle to) noexcept {
    using Out = Result<uint32>;
    SoftObjectRef<FoliageType> type(FoliageAllocator());
    auto read = world.With<FoliageCellComponent>(
        from, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            if (block >= component.Types().Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const SoftObjectRef<FoliageType>& source = component.Types()[block];
            return type.TryAssign(source.asset, source.objectPath.View());
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    return world.With<FoliageCellComponent>(to, [&type](FoliageCellComponent& component) noexcept {
        return component.FindOrAddType(type);
    });
}

} // namespace

Result<ObjectHandle> FoliageEditState::CellBeside(const Cell& from,
                                                  const IntVec2& number) noexcept {
    // 만든 칸을 적을 자리를 먼저 잡는다. 적지 못하면 취소할 때 지울 수 없다.
    if (auto reserved = spawnedCells.TryReserve(spawnedCells.Size() + 1); !reserved) {
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    FoliageCellKey key;
    key.level = from.level;
    key.cell = number;
    key.gridSize = from.gridSize;
    key.runtimeGrid = from.runtimeGrid;
    key.worldLayers = from.worldLayers.View();
    auto actor = cellTable.Find(key);
    if (actor && actor.Value().IsNull()) {
        actor = sink.SpawnCell(world, key);
        if (actor) {
            (void)spawnedCells.TryPushBack(actor.Value());
            if (auto added = cellTable.Add(key, actor.Value()); !added) {
                return Result<ObjectHandle>::Failure(added.Error());
            }
        }
    }

    if (!actor) {
        return actor;
    }

    return world.With<FoliageCellActor>(
        actor.Value(), [](const FoliageCellActor& cell) noexcept { return cell.FoliageHandle(); });
}

Result<void> FoliageEditState::CrossCells() noexcept {
    Array<Crossing> crossings(FoliageAllocator());
    for (usize index = 0; canCrossCells && index < targets.Size(); ++index) {
        const Target& target = targets[index];
        const Cell& cell = cells[target.cell];
        // 사본은 원본의 칸에 만들므로 고치지 않았어도 본다.
        if (!cell.isInPlace || (!target.isCopy && target.now == target.before)) {
            continue;
        }

        auto number = FoliageCellGrid::CellAt(cell.place.TransformPoint(Vec3d(target.now.position)),
                                              cell.gridSize);
        if (!number) {
            return Result<void>::Failure(number.Error());
        }

        if (number.Value() == cell.number) {
            continue;
        }

        if (auto pushed = crossings.TryPushBack(Crossing{index, number.Value()}); !pushed) {
            return pushed;
        }
    }

    // targets는 이미 칸, 묶음, 식생 번호의 차례다.
    algo::Sort(crossings.View(), [this](const Crossing& left, const Crossing& right) noexcept {
        const Target& a = targets[left.target];
        const Target& b = targets[right.target];
        if (a.cell != b.cell) {
            return a.cell < b.cell;
        }

        if (a.key.block != b.key.block) {
            return a.key.block < b.key.block;
        }

        if (!(left.number == right.number)) {
            return left.number.x != right.number.x ? left.number.x < right.number.x
                                                   : left.number.y < right.number.y;
        }

        return left.target < right.target;
    });
    for (usize first = 0; first < crossings.Size();) {
        const Target& head = targets[crossings[first].target];
        usize last = first;
        while (last < crossings.Size() && crossings[last].number == crossings[first].number &&
               targets[crossings[last].target].cell == head.cell &&
               targets[crossings[last].target].key.block == head.key.block) {
            ++last;
        }

        if (auto crossed = CrossTo(crossings.View().Slice(first, last - first)); !crossed) {
            return crossed;
        }

        first = last;
    }

    return Result<void>::Success();
}

Result<void> FoliageEditState::CrossTo(Span<const Crossing> crossings) noexcept {
    using Out = Result<void>;
    const Target& head = targets[crossings[0].target];
    const Cell& from = cells[head.cell];
    const uint32 block = head.key.block;
    auto to = CellBeside(from, crossings[0].number);
    if (!to) {
        return Out::Failure(to.Error());
    }

    auto newBlock = CopyFoliageBlockType(world, from.component, block, to.Value());
    if (!newBlock) {
        return Out::Failure(newBlock.Error());
    }

    auto place = world.With<FoliageCellComponent>(
        to.Value(), [](const FoliageCellComponent& component) noexcept {
            return component.WorldTransformOrComponents();
        });
    if (!place) {
        return Out::Failure(place.Error());
    }

    Array<uint32> ids(FoliageAllocator());
    Array<FoliageInstance> instances(FoliageAllocator());
    if (auto reserved = ids.TryReserve(crossings.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = instances.TryReserve(crossings.Size()); !reserved) {
        return reserved;
    }

    // 옛 바닥 번호 → 새 바닥 번호다. 볼륨도 같다.
    HashMap<uint32, uint32> bases(FoliageAllocator());
    HashMap<uint32, uint32> volumes(FoliageAllocator());
    for (const Crossing& crossing : crossings) {
        const Target& target = targets[crossing.target];
        FoliageInstance instance = target.now;
        // 둘 다 제자리에 있는 칸이라 가운데만 다르고 회전과 크기는 없다.
        instance.position = Vector3<float>(from.place.TransformPoint(Vec3d(instance.position)) -
                                           place.Value().translation);
        if (instance.base != FoliageInstance::NoBase) {
            const uint32* known = bases.Find(instance.base);
            if (known == nullptr) {
                auto base = CopyFoliageBase(world, from.component, instance.base, to.Value());
                if (!base) {
                    return Out::Failure(base.Error());
                }

                if (auto added = bases.Insert(instance.base, base.Value()); !added) {
                    return Out::Failure(added.Error());
                }

                known = bases.Find(instance.base);
            }

            instance.base = *known;
        }

        if (instance.volume != FoliageInstance::NoVolume) {
            const uint32* known = volumes.Find(instance.volume);
            if (known == nullptr) {
                auto volume =
                    CopyFoliageVolumeRow(world, from.component, instance.volume, to.Value());
                if (!volume) {
                    return Out::Failure(volume.Error());
                }

                if (auto added = volumes.Insert(instance.volume, volume.Value()); !added) {
                    return Out::Failure(added.Error());
                }

                known = volumes.Find(instance.volume);
            }

            instance.volume = *known;
        }

        (void)ids.TryPushBack(target.key.id);
        (void)instances.TryPushBack(instance);
    }

    auto moved =
        edits.MoveTo(from.component, block, ids.View(), to.Value(), newBlock.Value(),
                     instances.View(), head.actorClass, FoliageStrokeEdits::MovedActors::Keep);
    if (!moved) {
        return moved;
    }

    for (usize index = 0; index < crossings.Size(); ++index) {
        Target& target = targets[crossings[index].target];
        target.key = FoliageInstanceKey{to.Value(), newBlock.Value(), instances[index].id};
        target.now = instances[index];
    }

    return Out::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
