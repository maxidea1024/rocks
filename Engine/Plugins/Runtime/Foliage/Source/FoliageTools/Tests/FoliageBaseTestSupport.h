#pragma once

// 바닥을 따라가는 식생 시험의 공용 틀이다(Docs/Design/Foliage 12.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageEditTestSupport.h"

#include <FoliageTools/Edit/FoliageBaseEdit.h>
#include <FoliageTools/Stroke/FoliageBaseChange.h>

namespace rocks::test::foliage_base {

using namespace rocks::test::foliage_edit;

inline Quatd Turned(const Vec3d& axis, double radians) noexcept {
    auto made = Quatd::TryFromAxisAngle(axis, radians);
    CHECK(made);
    return made ? made.Value() : Quatd::Identity();
}

// component를 바닥으로 적은 줄이다. 칸의 차례다.
inline Array<FoliageRowKey> RowsOf(World& world, ObjectHandle component) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    CHECK(world.GetSubsystem<FoliageWorldSubsystem>()->AppendCells(cells));
    Array<FoliageRowKey> rows(FoliageAllocator());
    for (const ObjectHandle cell : cells) {
        usize count = 0;
        CHECK(
            world.With<FoliageCellComponent>(cell, [&](const FoliageCellComponent& value) noexcept {
                count = value.Bases().Size();
            }));
        for (usize row = 0; row < count; ++row) {
            auto ref = Result<EntityRef>::Failure(ErrorCode::NotFound);
            CHECK(world.With<FoliageCellComponent>(
                cell, [&](const FoliageCellComponent& value) noexcept {
                    ref = value.Bases()[row].component.ToRef(FoliageAllocator());
                }));
            if (ref && world.Resolve(ref.Value(), world.PersistentLevel()) == component) {
                CHECK(rows.TryPushBack(FoliageRowKey{cell, static_cast<uint32>(row)}));
            }
        }
    }

    return rows;
}

// row에 저장된 변환이다. 비운 줄이면 isEmpty가 참이다.
inline Transform StoredPlace(World& world, const FoliageRowKey& row,
                             bool* isEmpty = nullptr) noexcept {
    Transform place;
    CHECK(
        world.With<FoliageCellComponent>(row.cell, [&](const FoliageCellComponent& value) noexcept {
            const FoliageBaseRef& base = value.Bases()[row.row];
            place = base.worldTransform;
            if (isEmpty != nullptr) {
                *isEmpty = base.component.IsNull();
            }
        }));
    return place;
}

// 식생의 밑동이다. 띄운 높이를 뺀 자리다.
inline Vec3d FootOf(World& world, const FoliageInstanceKey& key) noexcept {
    const FoliageInstance value = ValueOf(world, key);
    Vec3d foot{};
    CHECK(
        world.With<FoliageCellComponent>(key.cell, [&](const FoliageCellComponent& cell) noexcept {
            const Transform pose(Quatd(value.rotation), Vec3d(value.position), Vec3d(value.scale));
            foot = cell.WorldTransformOrComponents().TransformPoint(
                pose.TransformPoint(Vec3d(0.0, 0.0, -static_cast<double>(value.zOffset))));
        }));
    return foot;
}

inline Array<Vec3d> FeetOf(World& world, const Array<FoliageInstanceKey>& keys) noexcept {
    Array<Vec3d> feet(FoliageAllocator());
    for (const FoliageInstanceKey& key : keys) {
        CHECK(feet.TryPushBack(FootOf(world, key)));
    }

    return feet;
}

inline Transform Shifted(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

} // namespace rocks::test::foliage_base
#endif
