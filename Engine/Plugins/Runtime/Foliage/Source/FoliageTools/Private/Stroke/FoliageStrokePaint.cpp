// 칠하기와 하나씩 놓기(Docs/Design/Foliage 9.7.1절). UE의 식은 FoliageEdMode.cpp의
// AddInstancesForBrush와 AddInstancesImp에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Surface/FoliageBaseNumber.h"
#include "FoliageStrokeState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Placement/FoliageBrushSampling.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <FoliageTools/Surface/FoliageFitCheck.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

namespace {

// 하나씩 놓을 때 붓의 가운데에서 위아래로 보는 거리(cm)다.
constexpr double FoliageSinglePlacementReach = 1.0;
// 붓의 선분은 가장자리에서 붓의 구를 조금 벗어난다(RandomSegmentInBrush).
constexpr double FoliageBrushOverreach = 1.001;
constexpr double FoliageFocusPadding = 1.0;

} // namespace

Result<FoliageStrokeOutcome> FoliageStroke::State::Paint(const FoliagePaintType& type,
                                                         const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    const FoliagePlacementRules& rules = type.Rules();
    const double area = math::Pi<double> * brush.radius * brush.radius;
    const usize desired = rules.DesiredCount(area, settings.paintDensity, random);
    const double reach = brush.radius * FoliageBrushOverreach +
                         static_cast<double>(rules.Radius(false)) + FoliageFocusPadding;
    if (auto focused = search.Focus(type.Type(), brush.center, reach); !focused) {
        return Out::Failure(focused.Error());
    }

    Array<FoliageFoundInstance> existing(FoliageAllocator());
    if (auto collected = search.Collect(brush.center, brush.radius, existing); !collected) {
        return Out::Failure(collected.Error());
    }

    return FillBrush(type, brush, desired, existing.View());
}

Result<FoliageStrokeOutcome>
FoliageStroke::State::FillBrush(const FoliagePaintType& type, const FoliageBrush& brush,
                                usize desired, Span<const FoliageFoundInstance> existing) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    constexpr usize BucketCount = FoliagePlacementRules::WeightBucketCount;
    FoliageStrokeOutcome outcome;
    if (desired <= existing.Size()) {
        return Out::Success(outcome);
    }

    usize existingCounts[BucketCount] = {};
    if (auto counted = CountBuckets(type, existing, Span<usize>(existingCounts)); !counted) {
        return Out::Failure(counted.Error());
    }

    const usize tries = math::Min(desired, FoliageStroke::MaxCandidates);
    outcome.isTruncated = tries < desired;
    const double spacing = static_cast<double>(type.Rules().Radius(false));
    CandidateSpacing others;
    others.origin = brush.center;
    Array<Candidate> candidates(FoliageAllocator());
    usize counts[BucketCount] = {};
    for (usize index = 0; index < tries; ++index) {
        const FoliageTraceSegment segment =
            RandomSegmentInBrush(brush.center, brush.normal, brush.radius, random);
        Candidate candidate;
        auto found = FindCandidate(type, segment, spacing, others, candidate, outcome);
        if (!found) {
            return Out::Failure(found.Error());
        }

        if (!found.Value()) {
            continue;
        }

        ++counts[candidate.bucket];
        if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    usize quotas[BucketCount] = {};
    for (usize bucket = 0; bucket < BucketCount; ++bucket) {
        quotas[bucket] = FoliagePlacementRules::BucketQuota(bucket, counts[bucket],
                                                            existingCounts[bucket], brush.pressure);
    }

    // 묶음마다 앞에서부터 놓는다.
    usize kept = 0;
    for (usize index = 0; index < candidates.Size(); ++index) {
        usize& quota = quotas[candidates[index].bucket];
        if (quota != 0) {
            --quota;
            candidates[kept++] = candidates[index];
        }
    }

    auto placed = Place(type, candidates.View().Slice(0, kept), outcome);
    return placed ? Out::Success(outcome) : Out::Failure(placed.Error());
}

Result<FoliageStrokeOutcome> FoliageStroke::State::PlaceOne(const FoliagePaintType& type,
                                                            const FoliageBrush& brush) noexcept {
    using Out = Result<FoliageStrokeOutcome>;
    const double spacing = static_cast<double>(type.Rules().Radius(true));
    if (auto focused = search.Focus(type.Type(), brush.center,
                                    spacing + FoliageSinglePlacementReach + FoliageFocusPadding);
        !focused) {
        return Out::Failure(focused.Error());
    }

    FoliageStrokeOutcome outcome;
    FoliageTraceSegment segment;
    segment.start = brush.center + brush.normal * FoliageSinglePlacementReach;
    segment.end = brush.center - brush.normal * FoliageSinglePlacementReach;
    CandidateSpacing others;
    others.origin = brush.center;
    Candidate candidate;
    auto found = FindCandidate(type, segment, spacing, others, candidate, outcome);
    if (!found) {
        return Out::Failure(found.Error());
    }

    if (found.Value()) {
        if (auto placed = Place(type, Span<const Candidate>(&candidate, 1), outcome); !placed) {
            return Out::Failure(placed.Error());
        }
    }

    return Out::Success(outcome);
}

Result<bool> FoliageStroke::State::FindCandidate(const FoliagePaintType& type,
                                                 const FoliageTraceSegment& segment, double spacing,
                                                 CandidateSpacing& others, Candidate& out,
                                                 FoliageStrokeOutcome& outcome) noexcept {
    using Out = Result<bool>;
    FoliageSurfaceQuery query;
    query.segment = segment;
    query.filter = &settings.filter;
    auto traced = tracer.Trace(query);
    if (!traced) {
        return Out::Failure(traced.Error());
    }

    if (!traced.Value()) {
        return Out::Success(false);
    }

    out.hit = *traced.Value();
    out.normal = out.hit.normal;
    if (type.AveragesNormal()) {
        auto averaged = tracer.AverageNormal(query, out.hit, type.NormalSampling());
        if (!averaged) {
            return Out::Failure(averaged.Error());
        }

        out.normal = averaged.Value();
    }

    const FoliagePlacementRules& rules = type.Rules();
    if (!rules.AcceptsHeight(out.hit.position.z) || !rules.AcceptsSlope(out.normal.z)) {
        return Out::Success(false);
    }

    if (spacing > 0.0) {
        // 뒤의 규칙에서 떨어져도 자리를 차지한다(UE와 같다).
        auto taken = TakeSpace(out.hit.position, spacing, others);
        if (!taken || !taken.Value()) {
            return taken;
        }
    }

    auto accepted = AcceptsColor(type, out.hit);
    if (!accepted && accepted.Error() == ErrorCode::NotReady) {
        ++outcome.waitingForMesh;
        return Out::Success(false);
    }

    if (accepted && accepted.Value()) {
        accepted = AcceptsLayers(type, out.hit, out.bucket);
    }

    if (!accepted || !accepted.Value()) {
        return accepted;
    }

    out.level = LevelFor(out.hit);
    if (!sink.CanEdit(world, out.level)) {
        ++outcome.refusedByLevel;
        return Out::Success(false);
    }

    return Out::Success(true);
}

Result<bool> FoliageStroke::State::TakeSpace(const Vec3d& position, double spacing,
                                             CandidateSpacing& others) noexcept {
    using Out = Result<bool>;
    const Vec3d local = position - others.origin;
    const Vec3d reach(spacing, spacing, spacing);
    const bool isFree = others.grid.VisitInBox(
        local - reach, local + reach, [&](uint32, const Vector3<float>& other) noexcept {
            return (Vec3d(other) - local).LengthSquared() > spacing * spacing;
        });
    if (!isFree || search.HasAny(position, spacing)) {
        return Out::Success(false);
    }

    auto added = others.grid.Add(static_cast<uint32>(others.grid.Count()), Vector3<float>(local));
    return added ? Out::Success(true) : Out::Failure(added.Error());
}

Result<bool> FoliageStroke::State::AcceptsColor(const FoliagePaintType& type,
                                                const FoliageSurfaceHit& hit) noexcept {
    using Out = Result<bool>;
    const FoliagePlacementRules& rules = type.Rules();
    if (!rules.UsesVertexColor()) {
        return Out::Success(true);
    }

    auto color = colors.ColorAt(hit);
    if (!color) {
        return Out::Failure(color.Error());
    }

    return Out::Success(!color.Value() || rules.AcceptsVertexColor(*color.Value()));
}

Result<bool> FoliageStroke::State::AcceptsLayers(const FoliagePaintType& type,
                                                 const FoliageSurfaceHit& hit,
                                                 usize& bucket) noexcept {
    using Out = Result<bool>;
    const FoliagePlacementRules& rules = type.Rules();
    bucket = FoliagePlacementRules::WeightBucketCount - 1;
    if (!rules.InclusionLayers().IsEmpty()) {
        auto weight = weights.Largest(hit, rules.InclusionLayers());
        if (!weight) {
            return Out::Failure(weight.Error());
        }

        if (weight.Value()) {
            if (!rules.AcceptsInclusionWeight(*weight.Value(), random)) {
                return Out::Success(false);
            }

            bucket = FoliagePlacementRules::WeightBucket(*weight.Value());
        }
    }

    if (!rules.ExclusionLayers().IsEmpty()) {
        auto weight = weights.Largest(hit, rules.ExclusionLayers());
        if (!weight) {
            return Out::Failure(weight.Error());
        }

        if (weight.Value() && !rules.AcceptsExclusionWeight(*weight.Value())) {
            return Out::Success(false);
        }
    }

    return Out::Success(true);
}

Result<void> FoliageStroke::State::CountBuckets(const FoliagePaintType& type,
                                                Span<const FoliageFoundInstance> existing,
                                                Span<usize> counts) noexcept {
    const Span<const AssetId> layers = type.Rules().InclusionLayers();
    if (layers.IsEmpty()) {
        counts[counts.Size() - 1] = existing.Size();
        return Result<void>::Success();
    }

    for (const FoliageFoundInstance& instance : existing) {
        auto base = bases.Find(instance.key);
        if (!base) {
            return Result<void>::Failure(base.Error());
        }

        if (base.Value().IsNull()) {
            continue;
        }

        auto kind = tracer.KindOf(base.Value());
        if (!kind) {
            return Result<void>::Failure(kind.Error());
        }

        auto owner = world.With<Component>(
            base.Value(), [](const Component& value) noexcept { return value.GetOwner(); });
        FoliageSurfaceHit hit;
        hit.position = instance.position;
        hit.surface.component = base.Value();
        hit.actor = owner ? owner.Value() : ObjectHandle{};
        hit.kind = kind.Value();
        auto weight = weights.Largest(hit, layers);
        if (!weight) {
            return Result<void>::Failure(weight.Error());
        }

        if (weight.Value()) {
            ++counts[FoliagePlacementRules::WeightBucket(*weight.Value())];
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageStroke::State::PlaceCandidate(const FoliagePaintType& type,
                                                  const Candidate& candidate,
                                                  Array<NewInstances>& collected) noexcept {
    const FoliagePlacementRules& rules = type.Rules();
    FoliageInstance instance;
    instance.scale = rules.RandomScale(random);
    instance.zOffset = rules.RandomZOffset(random);
    instance.preAlignRotation = rules.RandomRotation(random);
    instance.rotation = instance.preAlignRotation;
    instance.flags = rules.UsesRandomYaw() ? 0 : FoliageInstance::NoRandomYaw;
    if (rules.AlignsToNormal()) {
        instance.rotation = rules.AlignedRotation(instance.preAlignRotation, candidate.normal);
        instance.flags |= FoliageInstance::AlignToNormal;
    }

    if (type.ChecksCollision()) {
        FoliageFitPose pose;
        pose.ground = candidate.hit.position;
        pose.rotation = instance.rotation;
        pose.scale = instance.scale;
        pose.zOffset = instance.zOffset;
        pose.alignToNormal = rules.AlignsToNormal();
        auto fits = DoesFoliageFit(tracer, candidate.hit, type.Shape(), pose);
        if (!fits) {
            return Result<void>::Failure(fits.Error());
        }

        if (!fits.Value()) {
            return Result<void>::Success();
        }
    }

    const Transform ground(Quatd(instance.rotation), candidate.hit.position, Vec3d(instance.scale));
    const Vec3d position =
        ground.TransformPoint(Vec3d(0.0, 0.0, static_cast<double>(instance.zOffset)));
    auto cell = CellAt(candidate.level, position);
    if (!cell) {
        return Result<void>::Failure(cell.Error());
    }

    // 새 식생을 받는 칸은 회전과 크기 없이 제자리에 있다(FoliageCellActor::IsInPlace).
    auto origin = world.With<FoliageCellComponent>(
        cell.Value(), [](const FoliageCellComponent& component) noexcept {
            return component.WorldTransformOrComponents().translation;
        });
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    instance.position = Vector3<float>(position - origin.Value());
    auto base = FindOrAddFoliageBase(world, cell.Value(), candidate.level,
                                     type.KeepsBase() ? candidate.hit.base : FoliageSurfaceBase{});
    if (!base) {
        return Result<void>::Failure(base.Error());
    }

    instance.base = base.Value();
    usize at = 0;
    while (at < collected.Size() && collected[at].cell != cell.Value()) {
        ++at;
    }

    if (at == collected.Size()) {
        NewInstances made;
        made.cell = cell.Value();
        if (auto pushed = collected.TryPushBack(Move(made)); !pushed) {
            return pushed;
        }
    }

    return collected[at].instances.TryPushBack(instance);
}

Result<void> FoliageStroke::State::Place(const FoliagePaintType& type,
                                         Span<const Candidate> candidates,
                                         FoliageStrokeOutcome& outcome) noexcept {
    Array<NewInstances> collected(FoliageAllocator());
    for (const Candidate& candidate : candidates) {
        if (auto placed = PlaceCandidate(type, candidate, collected); !placed) {
            return placed;
        }
    }

    for (NewInstances& group : collected) {
        auto block = world.With<FoliageCellComponent>(
            group.cell, [&type](FoliageCellComponent& component) noexcept {
                return component.FindOrAddType(type.Type());
            });
        if (!block) {
            return Result<void>::Failure(block.Error());
        }

        if (auto added =
                edits.Add(group.cell, block.Value(), group.instances.View(), type.ActorClass());
            !added) {
            return added;
        }

        outcome.added += group.instances.Size();
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
