#pragma once

#include <Meta/Annotations.h>
#include <Navigation/NavModifierComponent.h>
#include <Navigation/NavSplineSubdivisionLod.h>
#include <Object/ObjectRefs.h>
#include <World/Spline/SplineComponent.h>

namespace rocks {

// spline을 감싼 관(tube)으로 navmesh에 area를 칠하는 컴포넌트다(UE USplineNavModifierComponent —
// Docs/Design/EngineRuntime 42.4.3절). 도로·강처럼 길게 휜 영역의 비용을 바꾸거나 막을 때 쓴다.
//
// spline을 subdivisionLod 문턱으로 직선 조각으로 펴고(CubicBezierTessellate), 이웃 점 쌍마다 폭
// strokeWidth·높이 strokeHeight 단면을 그 조각 방향(수평 heading)으로 돌린 8점 Convex modifier
// 하나를 낸다. area 규칙은 NavModifierComponent와 같다(빈 area는 Null). includeAgentHeight·
// failsafeExtent는 쓰지 않는다(UE와 같다).
//
// spline은 attachedSpline(같은 주인의 SplineComponent)이고, 비면 주인 root다. 찾지 못하면 아무것도
// 칠하지 않고 Warning을 낸다(다음 전체 navmesh 빌드까지 컴포넌트마다 한 번). 점이 2개 미만이어도
// 아무것도 칠하지 않는다.
//
// 사용 예:
//   auto road = world.AddComponent<SplineNavModifierComponent>(roadActor);   // root가 spline
//   (void)world.With<SplineNavModifierComponent>(road.Value(),
//       [&](SplineNavModifierComponent& value) noexcept {
//           value.SetArea(roadAreaName);
//           (void)value.SetStrokeSize(400.0, 200.0);
//       });
//
// 따라가기: spline 변환과 spline 값 바뀜(점 setter·UpdateSpline)을 다음 navigation Tick에 다시
// 모은다. updateNavDataOnSplineChange가 거짓이면 그 둘을 무시하고,
// UpdateNavigationWithComponentData 나 다른 주인 Primitive 바뀜에만 다시 모은다. 필드를 직접 고치면
// RefreshNavigationModifiers를 부른다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Spline Nav Modifier", Category = "Navigation")
class ROCKS_NAVIGATION_API SplineNavModifierComponent : public NavModifierComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit SplineNavModifierComponent(Allocator& allocator) noexcept;

    // 관 폭·높이 기본값(cm)이다(UE StrokeWidth·StrokeHeight 500).
    static constexpr double DefaultStrokeSize = 500.0;
    // 관 폭·높이의 최솟값(cm)이다(UE ClampMin 10).
    static constexpr double MinimumStrokeSize = 10.0;

    // 쓸 spline이다(같은 주인의 SplineComponent — 비면 주인 root). 바뀌면 다시 모은다.
    void SetAttachedSpline(WeakObjectRef<SplineComponent> spline) noexcept;

    // 관 폭·높이(cm)를 바꾸고 바뀌면 다시 모은다. 오류: InvalidArgument(비유한·MinimumStrokeSize
    // 미만 — 값은 그대로).
    Result<void> SetStrokeSize(double width, double height) noexcept;

    // 펴기 세밀도를 바꾸고 바뀌면 다시 모은다.
    void SetSubdivisionLod(NavSplineSubdivisionLod lod) noexcept;

    // spline 바뀜을 따를지를 바꾼다(거짓 → 참이면 다시 모은다).
    void SetUpdateNavDataOnSplineChange(bool update) noexcept;

    // 지금 값으로 다시 모은다(UE UpdateNavigationWithComponentData — Rocks는 모든 빌드·World에서
    // 동작한다, 차이 9). updateNavDataOnSplineChange가 거짓일 때 spline 바뀜을 반영하는 길이다.
    void UpdateNavigationWithComponentData() noexcept;

    // 펴기 문턱(cm)이다(UE GetSubdivisionThreshold — Low 500, Medium 250, High 100, Ultra 10).
    double SubdivisionThreshold() const noexcept;

    // 찾은 spline이다(attachedSpline 또는 주인 root가 등록된 같은 주인의 SplineComponent일 때 —
    // 아니면 null).
    ObjectHandle FindSpline() const noexcept;

    // spline 관 조각들을 낸다(42.4.3절). 오류: NotFound(area 이름), InvalidArgument(바꾸기 Null·
    // LowHeight, 비유한·최솟값 미만 stroke, 비유한 spline transform·점·접선), OutOfMemory·Overflow.
    // spline을 찾지 못하거나 점이 2개 미만이면 성공(낼 것 없음)이다.
    Result<void> AppendNavigationModifiers(const NavModifierCollectContext& context,
                                           NavGeometry& out) const noexcept override;

    // 찾은 spline의 바뀜은 updateNavDataOnSplineChange일 때만, spline을 못 찾은 상태면 모든 바뀜을,
    // 다른 주인 Primitive 바뀜은 따르지 않는다(관 모양은 spline에만 달렸다).
    bool FollowsChangeOf(ObjectHandle source) const noexcept override;

    // 찾은 spline이다(spline이 root이거나 그 자손이면 root 이동도 전해진다).
    ObjectHandle TransformSource() const noexcept override;

    // spline 바뀜(변환·점)을 따라 다시 모을지다(UE bUpdateNavDataOnSplineChange).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Rebuilds the painted navigation area when the spline changes.")
    bool updateNavDataOnSplineChange = true;
    // 쓸 spline(같은 주인 — 비면 주인 root)이다(UE AttachedSpline — 차이 12).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Spline component of the owner to paint along; empty uses the root.")
    WeakObjectRef<SplineComponent> attachedSpline;
    // 관 단면 폭(cm, ≥ 10)이다(UE StrokeWidth).
    ROCKS_PROPERTY(Edit, Category = "Navigation", Min = 10,
                   Help = "Width of the painted tube in centimeters.")
    double strokeWidth = DefaultStrokeSize;
    // 관 단면 높이(cm, ≥ 10)다(UE StrokeHeight).
    ROCKS_PROPERTY(Edit, Category = "Navigation", Min = 10,
                   Help = "Height of the painted tube in centimeters.")
    double strokeHeight = DefaultStrokeSize;
    // 펴기 세밀도다(UE SubdivisionLOD).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "How finely the spline is split into straight tube segments.")
    NavSplineSubdivisionLod subdivisionLod = NavSplineSubdivisionLod::Medium;
};

} // namespace rocks
