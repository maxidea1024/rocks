// 물리·영역 시험 노드다(UE UEnvQueryTest_Trace·_Overlap·_Volume — Docs/Design/AiRuntime 12.6절).
#include "../AiLog.h"
#include "EnvQueryDescription.h"
#include "EnvQueryTraceHelpers.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryItemIterator.h>
#include <Ai/Eqs/EnvQueryTestOverlap.generated.h>
#include <Ai/Eqs/EnvQueryTestOverlap.h>
#include <Ai/Eqs/EnvQueryTestTrace.generated.h>
#include <Ai/Eqs/EnvQueryTestTrace.h>
#include <Ai/Eqs/EnvQueryTestVolume.generated.h>
#include <Ai/Eqs/EnvQueryTestVolume.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Collision/CollisionShape.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Physics/WorldCollision.h>
#include <World/Volume.generated.h>
#include <World/Volume.h>
#include <World/World.h>

namespace rocks {

namespace {

// 무시 목록에 하나를 더한다(null은 더하지 않는다). 할당 실패는 질의 저장 실패다.
bool PushEqsIgnored(EnvQueryInstance& query, Array<ObjectHandle>& ignored,
                    ObjectHandle actor) noexcept {
    if (actor.IsNull()) {
        return true;
    }

    if (auto pushed = ignored.TryPushBack(actor); !pushed) {
        query.FailStorage(pushed.Error());
        return false;
    }

    return true;
}

// --- Trace ---

class TraceRuntime final : public EnvQueryRuntimeTest {
public:
    explicit TraceRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeTest(allocator, EnvTestCost::High, EnvQueryItemTypeVectorBase::Get()),
          trace(allocator) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const bool wantsHit = BoolValue().Value(bind);
        const bool fromContext = traceFromContext.Value(bind);
        const double itemZ = static_cast<double>(itemHeightOffset.Value(bind));
        const double contextZ = static_cast<double>(contextHeightOffset.Value(bind));
        Array<Vec3d> contexts(query.ScratchAllocator());
        if (!query.PrepareContext(context, contexts)) {
            return;
        }

        Array<ObjectHandle> ignored(query.ScratchAllocator());
        (void)query.PrepareContext(context, ignored);
        // UE RunTraces: profile을 찾지 못하면 Error 뒤 모든 item이 바라는 값의 반대다.
        if (trace.mode == EnvQueryTrace::GeometryByProfile &&
            query.GetWorld().CollisionProfiles().FindProfile(trace.profile.View()) == nullptr) {
            Log::Error(LogEqs,
                       "Query [{Query}]: trace profile {Profile} is not in the collision profile "
                       "table; the trace test fails",
                       query.QueryName(), trace.profile.View());
            for (EnvQueryItemIterator it(*this, query); it; ++it) {
                it.SetScore(Purpose(), FilterType(), !wantsHit, wantsHit);
            }

            return;
        }

        // GeometryByChannel은 그 채널, 그 밖(Navigation 등)은 WorldStatic이다(UE 기본).
        const QueryFilter filter =
            trace.mode == EnvQueryTrace::GeometryByProfile
                ? QueryFilter::ByProfile(trace.profile.View())
                : QueryFilter::ByChannel(trace.mode == EnvQueryTrace::GeometryByChannel
                                             ? trace.channel
                                             : CollisionChannel::WorldStatic);
        for (Vec3d& at : contexts) {
            at.z += contextZ;
        }

        const Vec3d extent(trace.extentX, trace.extentY, trace.extentZ);
        const usize shared = ignored.Size();
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const Vec3d item = ItemLocation(query, it.Index()) + Vec3d(0.0, 0.0, itemZ);
            if (!PushEqsIgnored(query, ignored, ItemActor(query, it.Index()))) {
                return;
            }

            const Span<const ObjectHandle> view(ignored.Data(), ignored.Size());
            for (const Vec3d& at : contexts) {
                Vec3d hit;
                const bool blocked = eqs_trace::RunEqsShapeTrace(
                    query.GetWorld(), filter, trace.shape, extent, trace.traceComplex,
                    fromContext ? at : item, fromContext ? item : at, view, hit);
                it.SetScore(Purpose(), FilterType(), blocked, wantsHit);
            }

            if (ignored.Size() > shared) {
                (void)ignored.TryRemoveAt(shared, ignored.Size() - shared);
            }
        }
    }

    void DescribeTo(const EnvQueryDescribeContext& describe,
                    StringBuilderBase& out) const noexcept override {
        out.AppendFormat("{}: ", NodeName());
        eqs_text::AppendFromOrTo(describe, traceFromContext, context, out);
        out.Append(" on ");
        // 채널이나 profile이 아닌 방식은 WorldStatic으로 돈다(RunTest).
        if (trace.mode == EnvQueryTrace::GeometryByChannel ||
            trace.mode == EnvQueryTrace::GeometryByProfile) {
            eqs_text::AppendTraceTarget(describe, trace, out);
        } else {
            out.Append(
                describe.world.CollisionProfiles().ChannelName(CollisionChannel::WorldStatic));
        }
    }

    void DescribeDetailsTo(const EnvQueryDescribeContext& describe,
                           StringBuilderBase& out) const noexcept override {
        eqs_text::AppendShape(trace.shape, Vec3d(trace.extentX, trace.extentY, trace.extentZ), out);
        out.Append(trace.traceComplex ? ", complex, " : ", ");
        AppendRules(describe, "hit", out);
    }

    eqs_trace::EnvTraceRuntime trace;
    AiDataProviderBoolValue traceFromContext;
    AiDataProviderFloatValue itemHeightOffset;
    AiDataProviderFloatValue contextHeightOffset;
    Guid context;
};

// --- Overlap ---

class OverlapRuntime final : public EnvQueryRuntimeTest {
public:
    explicit OverlapRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeTest(allocator, EnvTestCost::High, EnvQueryItemTypeVectorBase::Get()) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const bool wantsHit = BoolValue().Value(query.BindContext());
        CollisionShape shape;
        switch (data.overlapShape) {
        case EnvOverlapShape::Box:
            shape = CollisionShape::Box(Vec3d(data.extentX, data.extentY, data.extentZ));
            break;
        case EnvOverlapShape::Sphere:
            shape = CollisionShape::Sphere(data.extentX);
            break;
        case EnvOverlapShape::Capsule:
            shape = CollisionShape::Capsule(data.extentX, data.extentZ);
            break;
        }

        Array<ObjectHandle> ignored(query.ScratchAllocator());
        if (data.skipOverlapQuerier) {
            (void)query.PrepareContext(GeneratedType<EnvQueryContextQuerier>::Id(), ignored);
        }

        const QueryFilter filter = QueryFilter::ByChannel(data.overlapChannel);
        QueryParams params;
        params.traceComplex = data.overlapComplex;
        const usize shared = ignored.Size();
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const Vec3d at = ItemLocation(query, it.Index()) + data.shapeOffset;
            if (!PushEqsIgnored(query, ignored, ItemActor(query, it.Index()))) {
                return;
            }

            params.ignoreActors = Span<const ObjectHandle>(ignored.Data(), ignored.Size());
            const bool hit =
                data.onlyBlockingHits
                    ? OverlapBlocking(query.GetWorld(), at, Quatd::Identity(), shape, filter,
                                      params)
                    : OverlapAny(query.GetWorld(), at, Quatd::Identity(), shape, filter, params);
            it.SetScore(Purpose(), FilterType(), hit, wantsHit);
            if (ignored.Size() > shared) {
                (void)ignored.TryRemoveAt(shared, ignored.Size() - shared);
            }
        }
    }

    void DescribeTo(const EnvQueryDescribeContext& context,
                    StringBuilderBase& out) const noexcept override {
        out.AppendFormat("{}: ", NodeName());
        eqs_text::AppendShape(TraceShape(), Vec3d(data.extentX, data.extentY, data.extentZ), out);
        out.AppendFormat(" on {}",
                         context.world.CollisionProfiles().ChannelName(data.overlapChannel));
    }

    void DescribeDetailsTo(const EnvQueryDescribeContext& context,
                           StringBuilderBase& out) const noexcept override {
        out.Append(data.onlyBlockingHits ? "blocking only, " : "");
        out.Append(data.overlapComplex ? "complex, " : "");
        AppendRules(context, "overlap", out);
    }

    EnvOverlapData data;

private:
    EnvTraceShape TraceShape() const noexcept {
        switch (data.overlapShape) {
        case EnvOverlapShape::Box:
            return EnvTraceShape::Box;
        case EnvOverlapShape::Sphere:
            return EnvTraceShape::Sphere;
        case EnvOverlapShape::Capsule:
            break;
        }

        return EnvTraceShape::Capsule;
    }
};

// --- Volume ---

// Volume과 미리 잰 bounds다(UE FVolumeBoundsCache).
struct EqsVolumeBounds {
    ObjectHandle volume;
    ComponentBounds bounds;
};

class VolumeRuntime final : public EnvQueryRuntimeTest {
public:
    VolumeRuntime(Allocator& allocator, EnvTestCost cost) noexcept
        : EnvQueryRuntimeTest(allocator, cost, EnvQueryItemTypeVectorBase::Get()) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        World& world = query.GetWorld();
        Array<ObjectHandle> candidates(query.ScratchAllocator());
        if (volumeContext != Guid{}) {
            (void)query.PrepareContext(volumeContext, candidates);
        } else if (volumeClass != Guid{}) {
            world.ForEachActor([&](ObjectHandle actor) noexcept {
                if (world.IsPendingDestroy(actor)) {
                    return;
                }

                auto matches = world.With<Actor>(
                    actor, [&](Actor& value) noexcept { return value.GetType().IsA(volumeClass); });
                if (matches && matches.Value()) {
                    (void)PushEqsIgnored(query, candidates, actor);
                }
            });
        }

        Array<EqsVolumeBounds> volumes(query.ScratchAllocator());
        for (const ObjectHandle candidate : candidates) {
            auto bounds = world.With<Volume>(
                candidate, [](Volume& volume) noexcept { return volume.VolumeBounds(); });
            if (!bounds || !bounds.Value().HasValue()) {
                continue;
            }

            if (auto pushed =
                    volumes.TryPushBack(EqsVolumeBounds{candidate, bounds.Value().Value()});
                !pushed) {
                query.FailStorage(pushed.Error());
                return;
            }
        }

        const bool wantsInside = BoolValue().Value(query.BindContext());
        // 처음 item은 통과 상태라 Volume이 없고 바라는 값이 거짓이면 할 일이 없다(UE).
        if (volumes.IsEmpty() && (skipTestIfNoVolumes || !wantsInside)) {
            return;
        }

        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const Vec3d location = ItemLocation(query, it.Index());
            bool inside = false;
            for (const EqsVolumeBounds& volume : volumes) {
                if (!InsideBox(volume.bounds, location)) {
                    continue;
                }

                if (!doComplexVolumeTest) {
                    inside = true;
                    break;
                }

                auto encompassed = world.With<Volume>(volume.volume, [&](Volume& value) noexcept {
                    return value.EncompassesPoint(location);
                });
                if (encompassed && encompassed.Value()) {
                    inside = true;
                    break;
                }
            }

            it.SetScore(Purpose(), FilterType(), inside, wantsInside);
        }
    }

    void DescribeTo(const EnvQueryDescribeContext& context,
                    StringBuilderBase& out) const noexcept override {
        out.AppendFormat("{}: ", NodeName());
        eqs_text::AppendContext(context, volumeContext != Guid{} ? volumeContext : volumeClass,
                                out);
    }

    void DescribeDetailsTo(const EnvQueryDescribeContext& context,
                           StringBuilderBase& out) const noexcept override {
        out.Append(doComplexVolumeTest ? "complex shape, " : "bounds only, ");
        AppendRules(context, "inside", out);
    }

    Guid volumeContext;
    Guid volumeClass;
    bool doComplexVolumeTest = false;
    bool skipTestIfNoVolumes = false;

private:
    // bounds 상자 안(경계 제외 — UE FBox::IsInside)이다.
    static bool InsideBox(const ComponentBounds& bounds, const Vec3d& point) noexcept {
        const Vec3d delta = point - bounds.origin;
        return math::Abs(delta.x) < bounds.boxExtent.x && math::Abs(delta.y) < bounds.boxExtent.y &&
               math::Abs(delta.z) < bounds.boxExtent.z;
    }
};

} // namespace

EnvQueryTestTrace::EnvQueryTestTrace(Allocator& allocator) noexcept
    : EnvQueryTest(allocator), traceData(allocator),
      context(GeneratedType<EnvQueryContextQuerier>::Id()) {
    SetWorkOnBoolValues();
    traceData.SetGeometryOnly();
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestTrace::CreateRuntimeTest(EnvQueryBuildContext& build) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    if (auto checked = build.CheckContextType(context, "context"); !checked) {
        return Created::Failure(checked.Error());
    }

    Allocator& allocator = build.NodeAllocator();
    auto made = UniquePtr<TraceRuntime>::TryMake(allocator, allocator);
    if (!made) {
        return Created::Failure(made.Error());
    }

    TraceRuntime& runtime = *made.Value();
    runtime.context = context;
    Result<void> copied = runtime.trace.CopyFrom(traceData, build);
    if (copied) {
        copied = runtime.traceFromContext.TryCopyFrom(traceFromContext, allocator);
    }

    if (copied) {
        copied = runtime.itemHeightOffset.TryCopyFrom(itemHeightOffset, allocator);
    }

    if (copied) {
        copied = runtime.contextHeightOffset.TryCopyFrom(contextHeightOffset, allocator);
    }

    if (!copied) {
        return Created::Failure(copied.Error());
    }

    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

EnvQueryTestOverlap::EnvQueryTestOverlap(Allocator& allocator) noexcept : EnvQueryTest(allocator) {
    SetWorkOnBoolValues();
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestOverlap::CreateRuntimeTest(EnvQueryBuildContext& build) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    auto made = UniquePtr<OverlapRuntime>::TryMake(build.NodeAllocator(), build.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    made.Value()->data = overlapData;
    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

EnvQueryTestVolume::EnvQueryTestVolume(Allocator& allocator) noexcept : EnvQueryTest(allocator) {
    SetWorkOnBoolValues();
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestVolume::CreateRuntimeTest(EnvQueryBuildContext& build) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    if (auto checked = build.CheckContextType(volumeContext, "volumeContext"); !checked) {
        return Created::Failure(checked.Error());
    }

    if (volumeClass != Guid{}) {
        if (auto checked =
                build.CheckDerivedClass(volumeClass, GeneratedType<Volume>::Id(), "volumeClass");
            !checked) {
            return Created::Failure(checked.Error());
        }
    }

    // UE PostEditChange: context가 있으면 Medium, 없으면(World를 훑음) High.
    const EnvTestCost cost = volumeContext != Guid{} ? EnvTestCost::Medium : EnvTestCost::High;
    auto made =
        UniquePtr<VolumeRuntime>::TryMake(build.NodeAllocator(), build.NodeAllocator(), cost);
    if (!made) {
        return Created::Failure(made.Error());
    }

    made.Value()->volumeContext = volumeContext;
    made.Value()->volumeClass = volumeClass;
    made.Value()->doComplexVolumeTest = doComplexVolumeTest;
    made.Value()->skipTestIfNoVolumes = skipTestIfNoVolumes;
    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

} // namespace rocks
