// 지형을 따라가기(Docs/Design/Foliage 12.5절, 12.6절). UE의 식은 InstancedFoliage.cpp의
// SnapInstancesForLandscape에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Placement/FoliageGroundAlign.h"
#include "../Surface/FoliageBaseNumber.h"
#include "../Surface/FoliageTerrainAreas.h"
#include "../Surface/FoliageTerrainGround.h"
#include "FoliageEditState.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Edit/FoliageTerrainSnap.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Placement/FoliagePaintTypeSource.h>
#include <FoliageTools/Surface/FoliageSurfaceBase.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 이보다 가까우면 이미 땅에 있는 것이다(cm²). UE와 같다.
constexpr double FoliageOnGroundSquared = 1.0e-4;

// 칸마다 지형 컴포넌트의 바닥 번호를 기억한다. 식생마다 이름을 만들지 않는다.
class FoliageTerrainBases {
public:
    explicit FoliageTerrainBases(World& world) noexcept : world_(world) {
    }

    // cell의 표에서 component의 번호를 찾고, 없으면 더한다. component는 null이 아니다.
    Result<uint32> Find(const FoliageEditState::Cell& cell, ObjectHandle component) noexcept {
        using Out = Result<uint32>;
        if (!(cell_ == cell.component)) {
            // 식생은 칸의 차례로 온다.
            cell_ = cell.component;
            numbers_.Clear();
        }

        if (const uint32* const known = numbers_.Find(component)) {
            return Out::Success(*known);
        }

        FoliageSurfaceBase base;
        base.component = component;
        auto placed =
            world_.With<SceneComponent>(component, [&base](const SceneComponent& value) noexcept {
                base.worldTransform = value.WorldTransformOrComponents();
            });
        if (!placed) {
            return Out::Failure(placed.Error());
        }

        auto number = FindOrAddFoliageBase(world_, cell.component, cell.level, base);
        if (number) {
            if (auto added = numbers_.Insert(component, number.Value()); !added) {
                return Out::Failure(added.Error());
            }
        }

        return number;
    }

private:
    World& world_;
    ObjectHandle cell_;
    HashMap<ObjectHandle, uint32> numbers_{FoliageAllocator()};
};

} // namespace

Result<SoftObjectRef<FoliageType>> FoliageEditState::TypeOf(ObjectHandle cell,
                                                            uint32 block) noexcept {
    using Out = Result<SoftObjectRef<FoliageType>>;
    SoftObjectRef<FoliageType> type(FoliageAllocator());
    auto read = world.With<FoliageCellComponent>(
        cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            if (block >= component.Types().Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const SoftObjectRef<FoliageType>& source = component.Types()[block];
            return type.TryAssign(source.asset, source.objectPath.View());
        });
    return read ? Out::Success(rocks::Move(type)) : Out::Failure(read.Error());
}

Result<FoliageInstance> FoliageEditState::OnSurface(const Target& target, const Vec3d& surface,
                                                    const FoliagePaintType* type,
                                                    const Vec3d* normal) noexcept {
    using Out = Result<FoliageInstance>;
    const Cell& cell = cells[target.cell];
    auto local = cell.place.TryInverseTransformPoint(surface);
    if (!local) {
        return Out::Failure(local.Error());
    }

    FoliageInstance after = target.now;
    if (type != nullptr && normal != nullptr) {
        AlignFoliageToNormal(type->Rules(), cell.place, *normal, after);
    }

    const Transform pose(Quatd(after.rotation), local.Value(), Vec3d(after.scale));
    after.position =
        Vector3<float>(pose.TransformPoint(Vec3d(0.0, 0.0, static_cast<double>(after.zOffset))));
    auto valid = after.Validate(NumericLimits<usize>::Max(), NumericLimits<usize>::Max());
    return valid ? Out::Success(after) : Out::Failure(valid.Error());
}

Result<void> FoliageEditState::RebindBases(Span<const FoliageBaseRebind> rebinds) noexcept {
    using Out = Result<void>;
    Array<FoliageRowKey> rows(FoliageAllocator());
    HashMap<FoliageRowKey, Guid> terrains(FoliageAllocator());
    HashMap<Guid, Optional<FoliageTerrainGround>> grounds(FoliageAllocator());
    for (const FoliageBaseRebind& rebind : rebinds) {
        if (terrains.Contains(rebind.row)) {
            continue;
        }

        if (auto pushed = rows.TryPushBack(rebind.row); !pushed) {
            return pushed;
        }

        if (auto added = terrains.Insert(rebind.row, rebind.terrain); !added) {
            return Out::Failure(added.Error());
        }

        if (!grounds.Contains(rebind.terrain)) {
            if (auto added = grounds.Insert(rebind.terrain,
                                            FoliageTerrainGround::Find(world, rebind.terrain));
                !added) {
                return Out::Failure(added.Error());
            }
        }
    }

    HashSet<FoliageRowKey> dead(FoliageAllocator());
    if (auto collected = CollectOnBases(rows.View(), dead); !collected) {
        return collected;
    }

    Array<FoliageInstance> values(FoliageAllocator());
    Array<bool> marks(FoliageAllocator());
    if (auto reserved = values.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = marks.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    // 이름과 자리가 옛 컴포넌트와 같은 새 컴포넌트는 같은 줄을 쓴다. 그런 줄은 비우지 않는다.
    HashSet<FoliageRowKey> reused(FoliageAllocator());
    FoliageTerrainBases bases(world);
    for (const Target& target : targets) {
        FoliageInstance value = target.now;
        const FoliageRowKey row{target.key.cell, value.base};
        const bool isBound = value.base != FoliageInstance::NoBase && dead.Contains(row);
        bool isGone = false;
        if (isBound) {
            const Cell& cell = cells[target.cell];
            const Optional<FoliageTerrainGround>& ground = *grounds.Find(*terrains.Find(row));
            const Optional<Vec3d> local =
                ground ? ground->LocalOf(FootOf(cell, value)) : Optional<Vec3d>();
            const ObjectHandle component = local ? ground->ComponentAt(*local) : ObjectHandle{};
            // 지우기로 한 지형은 정리하기 전까지 색인에 남아 있다.
            isGone = component.IsNull() || world.IsPendingDestroy(component);
            if (!isGone) {
                auto number = bases.Find(cell, component);
                if (!number) {
                    return Out::Failure(number.Error());
                }

                value.base = number.Value();
                const FoliageRowKey used{target.key.cell, value.base};
                if (dead.Contains(used)) {
                    if (auto added = reused.Add(used); !added) {
                        return Out::Failure(added.Error());
                    }
                }
            }
        }

        (void)values.TryPushBack(value);
        (void)marks.TryPushBack(isGone);
    }

    if (auto set = SetAll(values.View()); !set) {
        return set;
    }

    if (auto removed = RemoveMarked(marks.View()); !removed) {
        return removed;
    }

    for (const FoliageRowKey& row : rows) {
        if (!dead.Contains(row) || reused.Contains(row)) {
            continue;
        }

        if (auto cleared = ClearBase(row); !cleared) {
            return cleared;
        }
    }

    return Out::Success();
}

Result<void> FoliageEditState::SnapToTerrain(const FoliageTerrainSnap& snap) noexcept {
    using Out = Result<void>;
    const Optional<FoliageTerrainGround> ground = FoliageTerrainGround::Find(world, snap.terrain);
    if (!ground) {
        return Out::Success();
    }

    auto areas = FoliageTerrainAreas::Make(*ground, snap.areas);
    if (!areas) {
        return Out::Failure(areas.Error());
    }

    const GroundAreas within{*ground, areas.Value()};
    HashSet<FoliageRowKey> rows(FoliageAllocator());
    if (auto collected = CollectOnBases(snap.rows, rows, &within); !collected) {
        return collected;
    }

    Array<FoliageInstance> values(FoliageAllocator());
    Array<bool> marks(FoliageAllocator());
    if (auto reserved = values.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = marks.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    FoliageTerrainBases bases(world);
    for (usize first = 0; first < targets.Size();) {
        const Group group = GroupAt(first);
        const FoliagePaintType* type = nullptr;
        bool isTypeKnown = snap.types == nullptr;
        for (usize index = group.first; index < group.last; ++index) {
            const Target& target = targets[index];
            const Cell& cell = cells[target.cell];
            (void)values.TryPushBack(target.now);
            (void)marks.TryPushBack(false);
            if (target.now.base == FoliageInstance::NoBase ||
                !rows.Contains(FoliageRowKey{target.key.cell, target.now.base})) {
                continue;
            }

            const Vec3d foot = FootOf(cell, target.now);
            const Optional<Vec3d> local = ground->LocalOf(foot);
            // Move가 먼저 옮긴 식생은 옮긴 자리에서 본다.
            const Optional<Vec3d> surface = local && areas.Value().Contains(*ground, *local)
                                                ? ground->SurfaceAt(*local)
                                                : Optional<Vec3d>();
            if (!surface) {
                continue;
            }

            if (ground->IsHole(*surface)) {
                marks[index] = snap.removesOverHoles;
                continue;
            }

            if ((*surface - foot).LengthSquared() < FoliageOnGroundSquared) {
                continue;
            }

            const bool isAligned = (target.now.flags & FoliageInstance::AlignToNormal) != 0;
            if (isAligned && !isTypeKnown) {
                auto ref = TypeOf(target.key.cell, target.key.block);
                if (!ref) {
                    return Out::Failure(ref.Error());
                }

                type = snap.types->Find(ref.Value());
                isTypeKnown = true;
            }

            const Optional<Vec3d> normal =
                isAligned && type != nullptr
                    ? ground->NormalAt(*surface,
                                       type->AveragesNormal() ? &type->NormalSampling() : nullptr)
                    : Optional<Vec3d>();
            auto after = OnSurface(target, *surface, type, normal ? &*normal : nullptr);
            if (!after) {
                return Out::Failure(after.Error());
            }

            const ObjectHandle component = ground->ComponentAt(*local);
            if (!component.IsNull()) {
                auto number = bases.Find(cell, component);
                if (!number) {
                    return Out::Failure(number.Error());
                }

                after.Value().base = number.Value();
            }

            values[index] = after.Value();
            isChanged = true;
        }

        first = group.last;
    }

    if (auto set = SetAll(values.View()); !set) {
        return set;
    }

    return RemoveMarked(marks.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
