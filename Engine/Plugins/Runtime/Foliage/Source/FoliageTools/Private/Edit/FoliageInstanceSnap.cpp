// 고른 식생을 바닥에 붙이기(Docs/Design/Foliage 11.5절). UE의 식은 FoliageEdMode.cpp의
// SnapInstancesForLevel에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Placement/FoliageGroundAlign.h"
#include "../Surface/FoliageBaseNumber.h"
#include "FoliageInstanceEditState.h"

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

namespace {

// 자기 자리보다 이만큼 위에서 시작한다(cm). 이미 바닥에 닿은 식생이 바닥을 놓치지 않는다.
constexpr double FoliageSnapLift = 1.0;
// 이만큼 아래까지 찾는다(cm).
constexpr double FoliageSnapReach = 10000.0;

// level의 면만 받는다. 바닥 번호는 자기 레벨 안의 것만 가리킬 수 있다.
class FoliageLevelVisitor final : public FoliageSurfaceVisitor {
public:
    FoliageLevelVisitor(World& world, ObjectHandle level) noexcept : world_(world), level_(level) {
    }

    FoliageSurfaceVerdict Visit(const FoliageSurfaceHit& hit) noexcept override {
        // 식생 위면 물려받을 바닥의 레벨을 본다. 보이는 컴포넌트는 저장되지 않는 Actor의 것이다.
        ObjectHandle actor = hit.actor;
        if (!hit.base.component.IsNull()) {
            auto owner =
                world_.With<Component>(hit.base.component, [](const Component& component) noexcept {
                    return component.GetOwner();
                });
            actor = owner ? owner.Value() : ObjectHandle{};
        }

        auto level = world_.GetActorLevel(actor);
        return level && level.Value() == level_ ? FoliageSurfaceVerdict::Accept
                                                : FoliageSurfaceVerdict::Skip;
    }

private:
    World& world_;
    ObjectHandle level_;
};

} // namespace

Result<FoliageSnapOutcome>
FoliageInstanceEdit::State::Snap(Span<const FoliagePaintType* const> types) noexcept {
    using Out = Result<FoliageSnapOutcome>;
    FoliageSnapOutcome outcome;
    FoliageSurfaceTracer tracer(world);
    for (usize first = 0; first < targets.Size();) {
        const Group group = GroupAt(first);
        const FoliageInstanceKey key = targets[first].key;
        const FoliagePaintType* type = nullptr;
        auto matched = world.With<FoliageCellComponent>(
            key.cell, [&](const FoliageCellComponent& component) noexcept {
                for (const FoliagePaintType* candidate : types) {
                    if (key.block < component.Types().Size() &&
                        candidate->Type() == component.Types()[key.block]) {
                        type = candidate;
                    }
                }
            });
        if (!matched) {
            return Out::Failure(matched.Error());
        }

        if (type == nullptr) {
            outcome.waitingForType += group.last - group.first;
        }

        for (usize index = group.first; type != nullptr && index < group.last; ++index) {
            auto snapped = SnapOne(*type, tracer, targets[index]);
            if (!snapped) {
                return Out::Failure(snapped.Error());
            }

            outcome.snapped += snapped.Value() ? 1 : 0;
            outcome.missed += snapped.Value() ? 0 : 1;
        }

        first = group.last;
    }

    isChanged = isChanged || outcome.snapped != 0;
    return Out::Success(outcome);
}

Result<bool> FoliageInstanceEdit::State::SnapOne(const FoliagePaintType& type,
                                                 FoliageSurfaceTracer& tracer,
                                                 Target& target) noexcept {
    using Out = Result<bool>;
    const Cell& cell = cells[target.cell];
    const Vec3d position = cell.place.TransformPoint(Vec3d(target.now.position));
    FoliageSurfaceQuery query;
    query.segment.start = position + Vec3d(0.0, 0.0, FoliageSnapLift);
    query.segment.end = position - Vec3d(0.0, 0.0, FoliageSnapReach);
    // 먼저 붙인 식생은 다음 Tick까지 옛 자리에 보인다. 겹쳐 선 둘이 서로의 옛 자리에 붙지 않게 모두
    // 뺀다.
    query.ignoredPlants = &keys;
    FoliageLevelVisitor sameLevel(world, cell.level);
    auto traced = tracer.Trace(query, &sameLevel);
    if (!traced) {
        return Out::Failure(traced.Error());
    }

    if (!traced.Value()) {
        return Out::Success(false);
    }

    const FoliageSurfaceHit& hit = *traced.Value();
    auto local = cell.place.TryInverseTransformPoint(hit.position);
    if (!local) {
        return Out::Failure(local.Error());
    }

    FoliageInstance after = target.now;
    after.position = Vector3<float>(local.Value());
    after.zOffset = 0.0f;
    after.base = FoliageInstance::NoBase;
    if (type.KeepsBase()) {
        auto base = FindOrAddFoliageBase(world, target.key.cell, cell.level, hit.base);
        if (!base) {
            return Out::Failure(base.Error());
        }

        after.base = base.Value();
    }

    if ((after.flags & FoliageInstance::AlignToNormal) != 0) {
        auto normal = FoliageGroundNormal(type, tracer, query, hit, &sameLevel);
        if (!normal) {
            return Out::Failure(normal.Error());
        }

        AlignFoliageToNormal(type.Rules(), cell.place, normal.Value(), after);
    }

    if (auto set =
            edits.Set(target.key.cell, target.key.block, Span<const FoliageInstance>(&after, 1));
        !set) {
        return Out::Failure(set.Error());
    }

    target.now = after;
    return Out::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
