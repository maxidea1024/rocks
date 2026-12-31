// 다시 적용(Docs/Design/Foliage 9.8절). UE의 식은 FoliageEdMode.cpp의
// ReapplyInstancesDensityForBrush와 ReapplyInstancesForBrush에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Surface/FoliageGroundSegment.h"
#include "FoliageStrokeState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Surface/FoliageFitCheck.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr double FoliageReapplyPadding = 1.0;

Transform FoliageCellPose(const FoliageInstance& instance) noexcept {
    return Transform(Quatd(instance.rotation), Vec3d(instance.position), Vec3d(instance.scale));
}

// 질의에서 뺄 Actor다. null이면 빈 목록이다.
Span<const ObjectHandle> OneFoliageActor(const ObjectHandle& actor) noexcept {
    return Span<const ObjectHandle>(&actor, actor.IsNull() ? 0 : 1);
}

} // namespace

Result<FoliageStrokeOutcome> FoliageStroke::State::Reapply(const FoliagePaintType& type,
                                                           const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    FoliageStrokeOutcome outcome;
    if (auto changed = ReapplyDensity(type, brush, outcome); !changed) {
        return Out::Failure(changed.Error());
    }

    if (!type.Reapply().ChangesInstances()) {
        return Out::Success(outcome);
    }

    if (auto focused = search.Focus(type.Type(), brush.center, brush.radius); !focused) {
        return Out::Failure(focused.Error());
    }

    Array<FoliageFoundInstance> found(FoliageAllocator());
    if (auto collected = search.Collect(brush.center, brush.radius, found); !collected) {
        return Out::Failure(collected.Error());
    }

    reapplyReach = brush.radius;
    HashSet<FoliageInstanceKey> removing(FoliageAllocator());
    Array<FoliageInstanceKey> removed(FoliageAllocator());
    ObjectHandle cell;
    bool canEdit = false;
    for (const FoliageFoundInstance& instance : found) {
        const FoliageInstanceKey& key = instance.key;
        if (reapplied.Contains(key) || edits.IsAdded(key)) {
            continue;
        }

        if (key.cell != cell) {
            cell = key.cell;
            canEdit = CanEditCell(cell);
        }

        if (!canEdit) {
            ++outcome.refusedByLevel;
            continue;
        }

        auto verdict = ReapplyTo(type, key, brush, removing);
        if (!verdict) {
            return Out::Failure(verdict.Error());
        }

        if (verdict.Value() == ReapplyVerdict::Waiting) {
            ++outcome.waitingForMesh;
            continue;
        }

        if (auto noted = reapplied.Add(key); !noted) {
            return Out::Failure(noted.Error());
        }

        if (verdict.Value() == ReapplyVerdict::Removed) {
            auto noted = removing.Add(key);
            auto pushed = noted ? removed.TryPushBack(key) : Result<void>::Failure(noted.Error());
            if (!pushed) {
                return Out::Failure(pushed.Error());
            }
        } else if (verdict.Value() == ReapplyVerdict::Changed) {
            ++outcome.changed;
        }
    }

    if (auto erased = RemoveAll(removed.View()); !erased) {
        return Out::Failure(erased.Error());
    }

    outcome.removed += removed.Size();
    return Out::Success(outcome);
}

Result<void> FoliageStroke::State::ReapplyDensity(const FoliagePaintType& type,
                                                  const FoliageBrush& brush,
                                                  FoliageStrokeOutcome& outcome) noexcept {
    const FoliageReapplyRules& items = type.Reapply();
    if (!items.density || items.densityFactor == 1.0f) {
        return Result<void>::Success();
    }

    const double reach = brush.radius + static_cast<double>(type.Rules().Radius(false)) +
                         FoliageReapplyPadding + brush.radius * 0.001;
    if (auto focused = search.Focus(type.Type(), brush.center, reach); !focused) {
        return focused;
    }

    Array<FoliageFoundInstance> existing(FoliageAllocator());
    if (auto collected = search.Collect(brush.center, brush.radius, existing); !collected) {
        return collected;
    }

    // 붓을 여러 번 찍어도 처음 수에 배율을 한 번만 곱한다.
    const usize atStart =
        edits.CountAtStart(type.Type(), brush.center, brush.radius, existing.View());
    const usize desired = static_cast<usize>(math::Round(
        static_cast<double>(atStart) * math::Max(static_cast<double>(items.densityFactor), 0.0)));
    if (items.densityFactor < 1.0f) {
        return Thin(existing.View(), desired, brush.pressure, outcome);
    }

    auto filled = FillBrush(type, brush, desired, existing.View());
    if (!filled) {
        return Result<void>::Failure(filled.Error());
    }

    outcome = filled.Value();
    return Result<void>::Success();
}

Result<FoliageStroke::State::ReapplyTarget>
FoliageStroke::State::ReadTarget(const FoliageInstanceKey& key) noexcept {
    ReapplyTarget target;
    target.key = key;
    auto read = world.With<FoliageCellComponent>(
        key.cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            if (key.block >= component.Blocks().Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const FoliageEditBlock& block = component.Blocks()[key.block];
            const usize at = block.Find(key.id);
            if (at == block.instances.Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            target.before = block.instances[at];
            target.cell = component.WorldTransformOrComponents();
            return Result<void>::Success();
        });
    if (!read) {
        return Result<ReapplyTarget>::Failure(read.Error());
    }

    target.after = target.before;
    target.ground =
        FoliageCellPose(target.before)
            .TransformPoint(Vec3d(0.0, 0.0, -static_cast<double>(target.before.zOffset)));
    target.worldGround = target.cell.TransformPoint(target.ground);
    if (const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>()) {
        if (const auto shown = foliage->FindDisplayed(key.cell, key.block, key.id)) {
            target.self.component = shown->component;
            target.self.item = shown->index;
        }

        target.selfActor = foliage->FindActor(key.cell, key.block, key.id);
    }

    return Result<ReapplyTarget>::Success(target);
}

void FoliageStroke::State::RandomizeTarget(const FoliagePaintType& type,
                                           ReapplyTarget& target) noexcept {
    const FoliagePlacementRules& rules = type.Rules();
    const FoliageReapplyRules& items = type.Reapply();
    FoliageInstance& after = target.after;
    bool isAligned = (after.flags & FoliageInstance::AlignToNormal) != 0;
    Quaternion<float> upright = isAligned ? after.preAlignRotation : after.rotation;
    bool isTurned = false;
    if (items.alignToNormal && rules.AlignsToNormal() != isAligned) {
        isAligned = rules.AlignsToNormal();
        after.flags ^= FoliageInstance::AlignToNormal;
        isTurned = true;
    }

    const bool hasRandomYaw = (after.flags & FoliageInstance::NoRandomYaw) == 0;
    if (items.randomYaw && rules.UsesRandomYaw() != hasRandomYaw) {
        upright = rules.RandomizeYaw(upright, random);
        after.flags ^= FoliageInstance::NoRandomYaw;
        isTurned = true;
    }

    if (items.randomPitch) {
        upright = rules.RandomizePitch(upright, random);
        isTurned = true;
    }

    if (isTurned) {
        after.preAlignRotation = upright;
        after.rotation = upright;
        target.realigns = isAligned;
    }

    if (items.scaleX || items.scaleY || items.scaleZ) {
        const Vector3<float> scale = rules.RandomScale(random);
        after.scale = Vector3<float>(items.scaleX ? scale.x : after.scale.x,
                                     items.scaleY ? scale.y : after.scale.y,
                                     items.scaleZ ? scale.z : after.scale.z);
    }

    if (items.zOffset) {
        after.zOffset = rules.RandomZOffset(random);
    }
}

Result<FoliageStroke::State::ReapplyVerdict>
FoliageStroke::State::ReapplySurface(const FoliagePaintType& type, ReapplyTarget& target) noexcept {
    using Out = Result<ReapplyVerdict>;
    const FoliagePlacementRules& rules = type.Rules();
    const FoliageReapplyRules& items = type.Reapply();
    const bool checksColor = items.vertexColor && rules.UsesVertexColor();
    const bool checksLayers = items.terrainLayers && (!rules.InclusionLayers().IsEmpty() ||
                                                      !rules.ExclusionLayers().IsEmpty());
    if (!target.realigns && !items.groundSlope && !checksColor && !checksLayers) {
        return Out::Success(ReapplyVerdict::Kept);
    }

    // 바뀌기 전의 위쪽을 따라 찾는다. 새로 뽑은 pitch와 상관없이 놓을 때의 땅을 지난다.
    const Vec3d up = target.cell.TransformDirection(
        Quatd(target.before.rotation).RotateVector(Vec3d(0.0, 0.0, 1.0)));
    FoliageSurfaceQuery query;
    query.segment = FoliageGroundSegment(target.worldGround, up);
    query.self = target.self;
    query.ignoredActors = OneFoliageActor(target.selfActor);
    auto traced = tracer.Trace(query);
    if (!traced) {
        return Out::Failure(traced.Error());
    }

    if (!traced.Value()) {
        if (target.realigns) {
            // 맞출 면이 없다. 회전은 바꾸지 않은 것으로 한다.
            target.after.rotation = target.before.rotation;
            target.after.preAlignRotation = target.before.preAlignRotation;
            target.after.flags = target.before.flags;
        }

        return Out::Success(ReapplyVerdict::Kept);
    }

    const FoliageSurfaceHit& hit = *traced.Value();
    Vec3d normal = hit.normal;
    if (type.AveragesNormal()) {
        FoliageNormalSampling sampling = type.NormalSampling();
        // 짧은 광선이라 늘리지 않으면 비탈에서 둘레가 모두 빗나간다.
        sampling.extension = sampling.radius * 2.0;
        auto averaged = tracer.AverageNormal(query, hit, sampling);
        if (!averaged) {
            return Out::Failure(averaged.Error());
        }

        normal = averaged.Value();
    }

    if (items.groundSlope && !rules.AcceptsSlope(normal.z)) {
        return Out::Success(ReapplyVerdict::Removed);
    }

    if (checksColor) {
        auto accepted = AcceptsColor(type, hit);
        if (!accepted && accepted.Error() == ErrorCode::NotReady) {
            return Out::Success(ReapplyVerdict::Waiting);
        }

        if (!accepted || !accepted.Value()) {
            return accepted ? Out::Success(ReapplyVerdict::Removed)
                            : Out::Failure(accepted.Error());
        }
    }

    if (checksLayers) {
        usize bucket = 0;
        auto accepted = AcceptsLayers(type, hit, bucket);
        if (!accepted || !accepted.Value()) {
            return accepted ? Out::Success(ReapplyVerdict::Removed)
                            : Out::Failure(accepted.Error());
        }
    }

    if (target.realigns) {
        // 법선은 월드의 것이고 회전은 칸 공간의 것이다.
        const Quatd turn = target.cell.rotation;
        const Quaternion<float> upright(turn * Quatd(target.after.preAlignRotation));
        auto local =
            (turn.Conjugate() * Quatd(rules.AlignedRotation(upright, normal))).TryNormalize();
        if (local) {
            target.after.rotation = Quaternion<float>(local.Value());
        }
    }

    return Out::Success(ReapplyVerdict::Kept);
}

Result<bool> FoliageStroke::State::KeepsSpace(const FoliagePaintType& type,
                                              const ReapplyTarget& target,
                                              const FoliageBrush& brush,
                                              HashSet<FoliageInstanceKey>& removing) noexcept {
    using Out = Result<bool>;
    const double spacing = static_cast<double>(type.Rules().Radius(false));
    if (!type.Reapply().radius || !(spacing > 0.0)) {
        return Out::Success(true);
    }

    // 옮긴 자리가 붓 밖일 수 있다. 붓과 이 식생의 둘레를 함께 본다.
    const Vec3d position = target.cell.TransformPoint(Vec3d(target.after.position));
    const double reach = math::Max((position - brush.center).Length(), brush.radius) + spacing +
                         FoliageReapplyPadding;
    if (reach > reapplyReach) {
        if (auto focused = search.Focus(type.Type(), brush.center, reach); !focused) {
            return Out::Failure(focused.Error());
        }

        reapplyReach = reach;
    }

    // 자신과 이번에 이미 지우기로 한 것은 보지 않는다. 그래서 겹친 둘이 함께 사라지지 않는다.
    if (auto added = removing.Add(target.key); !added) {
        return Out::Failure(added.Error());
    }

    const bool isFree = !search.HasAny(position, spacing, &removing);
    (void)removing.Erase(target.key);
    return Out::Success(isFree);
}

Result<bool> FoliageStroke::State::StillFits(const FoliagePaintType& type,
                                             const ReapplyTarget& target) noexcept {
    using Out = Result<bool>;
    if (!type.Reapply().collision) {
        return Out::Success(true);
    }

    FoliageSurfaceQuery query;
    query.segment = FoliageGroundSegment(target.worldGround, Vec3d(0.0, 0.0, 1.0));
    query.self = target.self;
    query.ignoredActors = OneFoliageActor(target.selfActor);
    auto traced = tracer.Trace(query);
    if (!traced) {
        return Out::Failure(traced.Error());
    }

    if (!traced.Value()) {
        // 땅이 없는 식생이다.
        return Out::Success(false);
    }

    const FoliageSurfaceHit& hit = *traced.Value();
    FoliageFitPose pose;
    pose.ground = hit.position;
    pose.rotation = Quaternion<float>(target.cell.rotation * Quatd(target.after.rotation));
    pose.scale = Vector3<float>(target.cell.scale * Vec3d(target.after.scale));
    pose.zOffset = target.after.zOffset;
    pose.alignToNormal = (target.after.flags & FoliageInstance::AlignToNormal) != 0;
    pose.self = target.self;
    pose.selfActor = target.selfActor;
    auto supported = IsFoliageSupported(tracer, hit, type.Shape(), pose);
    if (!supported || !supported.Value()) {
        return supported;
    }

    // 겹침은 식생이 실제로 있는 자리에서 본다.
    pose.ground = target.worldGround;
    return IsFoliageClear(tracer, hit, type.Shape(), pose);
}

Result<FoliageStroke::State::ReapplyVerdict>
FoliageStroke::State::ReapplyTo(const FoliagePaintType& type, const FoliageInstanceKey& key,
                                const FoliageBrush& brush,
                                HashSet<FoliageInstanceKey>& removing) noexcept {
    using Out = Result<ReapplyVerdict>;
    auto read = ReadTarget(key);
    if (!read) {
        return Out::Failure(read.Error());
    }

    ReapplyTarget& target = read.Value();
    RandomizeTarget(type, target);
    auto verdict = ReapplySurface(type, target);
    if (!verdict || verdict.Value() != ReapplyVerdict::Kept) {
        return verdict;
    }

    if (type.Reapply().height && !type.Rules().AcceptsHeight(target.worldGround.z)) {
        return Out::Success(ReapplyVerdict::Removed);
    }

    FoliageInstance& after = target.after;
    const FoliageInstance& before = target.before;
    if (after.rotation != before.rotation || after.scale != before.scale ||
        after.zOffset != before.zOffset) {
        const Transform ground(Quatd(after.rotation), target.ground, Vec3d(after.scale));
        after.position = Vector3<float>(
            ground.TransformPoint(Vec3d(0.0, 0.0, static_cast<double>(after.zOffset))));
    }

    auto accepted = KeepsSpace(type, target, brush, removing);
    if (accepted && accepted.Value()) {
        accepted = StillFits(type, target);
    }

    if (!accepted || !accepted.Value()) {
        return accepted ? Out::Success(ReapplyVerdict::Removed) : Out::Failure(accepted.Error());
    }

    if (after == before) {
        return Out::Success(ReapplyVerdict::Kept);
    }

    // 바로 고쳐, 뒤의 식생이 새 자리를 보고 radius를 정하게 한다.
    auto set = edits.Set(key.cell, key.block, after);
    return set ? Out::Success(ReapplyVerdict::Changed) : Out::Failure(set.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
