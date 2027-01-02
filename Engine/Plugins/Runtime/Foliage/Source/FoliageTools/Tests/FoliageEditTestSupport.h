#pragma once

// 놓은 식생을 고르고 고치는 시험의 공용 틀이다(Docs/Design/Foliage 11.5절, 11.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageActorStrokeTestSupport.h"

#include <FoliageTools/Edit/FoliageInstanceEdit.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>

namespace rocks::test::foliage_edit {

using namespace rocks::test::foliage_actor_stroke;

inline Array<FoliageInstanceKey> KeysOf(const Array<FoliageFoundInstance>& found) noexcept {
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    for (const FoliageFoundInstance& each : found) {
        CHECK(keys.TryPushBack(each.key));
    }

    return keys;
}

inline Array<FoliageInstanceKey> AllKeys(StrokeBench& bench) noexcept {
    return KeysOf(bench.Find(Vec3d::Zero(), 100000.0));
}

// key의 식생이다. 없으면 번호가 0이다.
inline FoliageInstance ValueOf(World& world, const FoliageInstanceKey& key) noexcept {
    FoliageInstance value;
    (void)world.With<FoliageCellComponent>(
        key.cell, [&](const FoliageCellComponent& cell) noexcept {
            const FoliageEditBlock& block = cell.Blocks()[key.block];
            const usize at = block.Find(key.id);
            value = at < block.instances.Size() ? block.instances[at] : value;
        });
    return value;
}

// keys의 식생을 모두 volume이 심은 것으로 적는다.
inline bool OwnAll(World& world, const Array<FoliageInstanceKey>& keys,
                   const Guid& volume) noexcept {
    SoftEntityId ref(FoliageAllocator());
    ref.entity = volume;
    for (const FoliageInstanceKey& key : keys) {
        FoliageInstance plant = ValueOf(world, key);
        auto owned =
            world.With<FoliageCellComponent>(key.cell, [&](FoliageCellComponent& cell) noexcept {
                auto row = cell.FindOrAddVolume(ref);
                if (!row) {
                    return Result<void>::Failure(row.Error());
                }

                plant.volume = row.Value();
                return cell.SetInstances(key.block, Span<const FoliageInstance>(&plant, 1));
            });
        if (!owned) {
            return false;
        }
    }

    return true;
}

// key의 식생을 심은 볼륨이다. 손으로 놓은 것이면 0이다.
inline Guid VolumeOf(World& world, const FoliageInstanceKey& key) noexcept {
    Guid volume{};
    const uint32 row = ValueOf(world, key).volume;
    CHECK(
        world.With<FoliageCellComponent>(key.cell, [&](const FoliageCellComponent& cell) noexcept {
            volume = row < cell.Volumes().Size() ? cell.Volumes()[row].entity : volume;
        }));
    return volume;
}

inline usize CountOwned(World& world, const Array<FoliageInstanceKey>& keys,
                        const Guid& volume) noexcept {
    usize count = 0;
    for (const FoliageInstanceKey& key : keys) {
        count += VolumeOf(world, key) == volume ? 1 : 0;
    }

    return count;
}

inline Vec3d PlaceOf(World& world, const FoliageInstanceKey& key) noexcept {
    Vec3d place{};
    CHECK(
        world.With<FoliageCellComponent>(key.cell, [&](const FoliageCellComponent& cell) noexcept {
            place = cell.WorldTransformOrComponents().TransformPoint(
                Vec3d(ValueOf(world, key).position));
        }));
    return place;
}

// id의 쿠킹한 판을 읽고 돌려준 값이 사는 동안 붙잡는다.
inline auto HoldType(StrokeBench& bench, uint64 id) noexcept {
    AssetRequest request;
    request.id = asset_test::FixedId(id);
    auto held = bench.surface.plants.cooked.manager->RequestAsset(request);
    CHECK(held && bench.surface.rig.Settle());
    return held;
}

// 고친 뒤의 key다.
inline FoliageInstanceKey Follow(const Array<FoliageKeyChange>& changes,
                                 const FoliageInstanceKey& key) noexcept {
    for (const FoliageKeyChange& change : changes) {
        if (change.before == key) {
            return change.after;
        }
    }

    return key;
}

inline FoliageInstanceEdit BeginEdit(StrokeBench& bench,
                                     Span<const FoliageInstanceKey> keys) noexcept {
    auto edit = FoliageInstanceEdit::Begin(bench.Current(), bench.sink, keys);
    if (!edit) {
        platform::Fatal("The foliage edit did not start");
    }

    return Move(edit.Value());
}

inline FoliageEditDelta Shift(double x, double y, double z) noexcept {
    FoliageEditDelta delta;
    delta.translation = Vec3d(x, y, z);
    return delta;
}

// 기록 하나를 되돌리거나 다시 한다. 되돌리기는 거꾸로 한다.
inline bool Replay(World& world, const Array<FoliageBlockChange>& changes, bool toBefore) noexcept {
    for (usize index = 0; index < changes.Size(); ++index) {
        const usize at = toBefore ? changes.Size() - 1 - index : index;
        if (!ApplyFoliageChange(world, changes[at], toBefore)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::test::foliage_edit
#endif
