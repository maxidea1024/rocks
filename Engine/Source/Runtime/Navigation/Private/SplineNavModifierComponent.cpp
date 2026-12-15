// spline 관 area modifier 컴포넌트(UE USplineNavModifierComponent — Docs/Design/EngineRuntime
// 42.4.3절).
#include "NavigationLog.h"

#include <Navigation/SplineNavModifierComponent.generated.h>
#include <Navigation/SplineNavModifierComponent.h>

#include <Core/Math/CubicBezier.h>
#include <Core/Math/MathUtility.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavModifierAreas.h>
#include <Navigation/NavModifierCollectContext.h>
#include <Navigation/NavModifierComponent.generated.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 펴기 문턱(cm)이다(UE GetSubdivisionThreshold).
constexpr double SplineNavThresholdLow = 500.0;
constexpr double SplineNavThresholdMedium = 250.0;
constexpr double SplineNavThresholdHigh = 100.0;
constexpr double SplineNavThresholdUltra = 10.0;
// UE USplineComponent Hermite 접선은 Bezier 조절점 거리의 3배다(UE HermiteToBezierFactor).
constexpr double SplineNavHermiteToBezier = 3.0;
// 관 단면 꼭짓점 수(YZ 사각형)와 조각 하나의 점 수다.
constexpr usize SplineNavCrossSectionVertices = 4;
constexpr usize SplineNavTubeVertices = SplineNavCrossSectionVertices * 2;
// spline이 가져야 하는 최소 점 수다(구간 하나).
constexpr int32 SplineNavMinimumPoints = 2;

bool SplineNavStrokeValid(double value) noexcept {
    return math::IsFinite(value) && value >= SplineNavModifierComponent::MinimumStrokeSize;
}

bool SplineNavAllocationFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Overflow;
}

// spline을 찾지 못한 Warning이다(수집 Warning 표 Source 칸 — 다음 전체 빌드까지 한 번).
void SplineNavWarnMissing(const NavModifierCollectContext& context,
                          ObjectHandle component) noexcept {
    if (context.warnings != nullptr &&
        !context.warnings->MarkWarned(component, NavCollectWarningKind::Source)) {
        return;
    }

    Log::Warning(navigation::LogNavigation,
                 "SplineNavModifierComponent #{Slot} found no spline component on its owner; it "
                 "marks nothing",
                 component.slot);
}

// spline 점 하나의 local 위치·접선이다.
struct SplineNavPoint {
    Vec3d position;
    Vec3d arrive;
    Vec3d leave;
};

Result<SplineNavPoint> SplineNavReadPoint(const SplineComponent& spline, int32 index) noexcept {
    auto position = spline.LocationAtSplinePoint(index, SplineCoordinateSpace::Local);
    auto arrive = spline.ArriveTangentAtSplinePoint(index, SplineCoordinateSpace::Local);
    auto leave = spline.LeaveTangentAtSplinePoint(index, SplineCoordinateSpace::Local);
    if (!position || !arrive || !leave) {
        return Result<SplineNavPoint>::Failure(
            !position ? position.Error() : (!arrive ? arrive.Error() : leave.Error()));
    }

    const SplineNavPoint point{position.Value(), arrive.Value(), leave.Value()};
    if (!point.position.IsFinite() || !point.arrive.IsFinite() || !point.leave.IsFinite()) {
        return Result<SplineNavPoint>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<SplineNavPoint>::Success(point);
}

// spline을 곡률에 맞춰 직선 조각 점들로 편다(UE SubdivideSpline — 닫힌 loop면 마지막 → 0 구간부터).
// 구간마다 시작점을 넣고 Bezier 펴기가 끝점까지 붙인다(구간 경계 점은 두 번 들어간다 — UE와 같다).
Result<void> SplineNavSubdivide(const SplineComponent& spline, double threshold,
                                Array<Vec3d>& out) noexcept {
    const int32 count = spline.SplinePointCount();
    int32 previous = spline.IsClosedLoop() ? count - 1 : -1;
    for (int32 index = 0; index < count; ++index) {
        if (previous >= 0) {
            Result<SplineNavPoint> a = SplineNavReadPoint(spline, previous);
            if (!a) {
                return Result<void>::Failure(a.Error());
            }

            Result<SplineNavPoint> b = SplineNavReadPoint(spline, index);
            if (!b) {
                return Result<void>::Failure(b.Error());
            }

            if (!out.TryPushBack(a.Value().position)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Result<void> tessellated = CubicBezierTessellate(
                out, a.Value().position,
                a.Value().position + a.Value().leave / SplineNavHermiteToBezier,
                b.Value().position - b.Value().arrive / SplineNavHermiteToBezier,
                b.Value().position, threshold);
            if (!tessellated) {
                return tessellated;
            }
        }

        previous = index;
    }

    return Result<void>::Success();
}

} // namespace

SplineNavModifierComponent::SplineNavModifierComponent(Allocator& allocator) noexcept
    : NavModifierComponent(allocator) {
}

void SplineNavModifierComponent::SetAttachedSpline(WeakObjectRef<SplineComponent> spline) noexcept {
    if (attachedSpline.Handle() != spline.Handle()) {
        attachedSpline = spline;
        RefreshNavigationModifiers();
    }
}

Result<void> SplineNavModifierComponent::SetStrokeSize(double width, double height) noexcept {
    if (!SplineNavStrokeValid(width) || !SplineNavStrokeValid(height)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (strokeWidth != width || strokeHeight != height) {
        strokeWidth = width;
        strokeHeight = height;
        RefreshNavigationModifiers();
    }

    return Result<void>::Success();
}

void SplineNavModifierComponent::SetSubdivisionLod(NavSplineSubdivisionLod lod) noexcept {
    if (subdivisionLod != lod) {
        subdivisionLod = lod;
        RefreshNavigationModifiers();
    }
}

void SplineNavModifierComponent::SetUpdateNavDataOnSplineChange(bool update) noexcept {
    if (updateNavDataOnSplineChange == update) {
        return;
    }

    updateNavDataOnSplineChange = update;
    if (update) {
        RefreshNavigationModifiers();
    }
}

void SplineNavModifierComponent::UpdateNavigationWithComponentData() noexcept {
    RefreshNavigationModifiers();
}

double SplineNavModifierComponent::SubdivisionThreshold() const noexcept {
    switch (subdivisionLod) {
    case NavSplineSubdivisionLod::Ultra:
        return SplineNavThresholdUltra;
    case NavSplineSubdivisionLod::High:
        return SplineNavThresholdHigh;
    case NavSplineSubdivisionLod::Medium:
        return SplineNavThresholdMedium;
    case NavSplineSubdivisionLod::Low:
        return SplineNavThresholdLow;
    }

    return SplineNavThresholdLow;
}

ObjectHandle SplineNavModifierComponent::FindSpline() const noexcept {
    if (!HasWorld()) {
        return ObjectHandle{};
    }

    World& world = GetWorld();
    const ObjectHandle owner = GetOwner();
    ObjectHandle candidate = attachedSpline.Handle();
    if (candidate.IsNull()) {
        auto root =
            world.With<Actor>(owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
        if (!root) {
            return ObjectHandle{};
        }

        candidate = root.Value();
    }

    auto found = world.With<SplineComponent>(candidate, [&](SplineComponent& spline) noexcept {
        return spline.IsRegistered() && spline.GetOwner() == owner;
    });
    return found && found.Value() && !world.IsPendingDestroy(candidate) ? candidate
                                                                        : ObjectHandle{};
}

bool SplineNavModifierComponent::FollowsChangeOf(ObjectHandle source) const noexcept {
    // 관 모양은 spline에만 달렸다: 찾은 spline의 바뀜은 플래그대로, spline이 없으면(주인 바뀜으로
    // 생겼을 수 있다) 따르고, 다른 주인 Primitive 바뀜은 따르지 않는다(UE와 같다).
    if (source.IsNull()) {
        return true;
    }

    const ObjectHandle spline = FindSpline();
    if (spline.IsNull()) {
        return true;
    }

    return source == spline ? updateNavDataOnSplineChange : false;
}

ObjectHandle SplineNavModifierComponent::TransformSource() const noexcept {
    return FindSpline();
}

Result<void>
SplineNavModifierComponent::AppendNavigationModifiers(const NavModifierCollectContext& context,
                                                      NavGeometry& out) const noexcept {
    if (!SplineNavStrokeValid(strokeWidth) || !SplineNavStrokeValid(strokeHeight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<NavModifierAreas> resolved = ResolveNavModifierAreas(context.areas, area, areaToReplace);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (!resolved.Value().emits) {
        return Result<void>::Success();
    }

    const ObjectHandle splineHandle = FindSpline();
    if (splineHandle.IsNull()) {
        SplineNavWarnMissing(context, Handle());
        return Result<void>::Success();
    }

    // spline local 공간 펴기 점과 spline 월드 transform(scale 포함 — UE GetComponentTransform)이다.
    Array<Vec3d> subdivisions(NavigationAllocator());
    Transform toWorld;
    auto read = context.world.With<SplineComponent>(
        splineHandle, [&](SplineComponent& spline) noexcept -> Result<void> {
            if (spline.SplinePointCount() < SplineNavMinimumPoints) {
                return Result<void>::Success();
            }

            toWorld =
                Transform(spline.WorldQuaternion(), spline.WorldLocation(), spline.WorldScale3D());
            // scale X·Y가 0이면 모든 조각의 수평 hull이 퇴화한다 — 조용히 빠지지 않게 거부한다.
            if (!toWorld.IsValid() || toWorld.scale.x == 0.0 || toWorld.scale.y == 0.0) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return SplineNavSubdivide(spline, SubdivisionThreshold(), subdivisions);
        });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    // 단면은 YZ 평면 사각형이다(UE CrossSectionRect).
    const double halfWidth = strokeWidth / 2.0;
    const double halfHeight = strokeHeight / 2.0;
    const Vec3d crossSection[SplineNavCrossSectionVertices] = {
        Vec3d(0.0, -halfWidth, -halfHeight),
        Vec3d(0.0, halfWidth, -halfHeight),
        Vec3d(0.0, halfWidth, halfHeight),
        Vec3d(0.0, -halfWidth, halfHeight),
    };

    const NavModifierAreas& areas = resolved.Value();
    for (usize index = 1; index < subdivisions.Size(); ++index) {
        const Vec3d& start = subdivisions[index - 1];
        const Vec3d& end = subdivisions[index];
        // 길이 0 조각(구간 경계 점 두 번)은 칠할 것이 없다(UE는 칠하지 않는 modifier를 만든다).
        if (start == end) {
            continue;
        }

        // 조각 수평 방향(UE HeadingAngle)으로 Z축 둘레를 돌린 단면을 두 끝에 놓는다.
        const Vec3d direction = end - start;
        const double heading = math::Atan2(direction.y, direction.x);
        const Quatd rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), heading);
        Vec3d tube[SplineNavTubeVertices];
        bool finite = true;
        for (usize vertex = 0; vertex < SplineNavCrossSectionVertices; ++vertex) {
            const Vec3d rotated = rotation.RotateVector(crossSection[vertex]);
            tube[vertex] = rotated + start;
            tube[vertex + SplineNavCrossSectionVertices] = rotated + end;
            finite = finite && tube[vertex].IsFinite() &&
                     tube[vertex + SplineNavCrossSectionVertices].IsFinite();
        }

        if (!finite) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Result<void> added = out.AddConvexModifier(Span<const Vec3d>(tube, SplineNavTubeVertices),
                                                   toWorld, areas.area, areas.replaceArea);
        if (!added) {
            // 입력은 유한하므로 InvalidArgument는 퇴화 hull(수평 길이가 거의 0인 조각)뿐이다 — 그
            // 조각만 건너뛴다(UE는 칠하지 않는 modifier를 만든다).
            if (SplineNavAllocationFailure(added.Error()) ||
                added.Error() != ErrorCode::InvalidArgument) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
