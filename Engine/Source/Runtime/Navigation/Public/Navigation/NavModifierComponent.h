#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Navigation/NavRelevantComponent.h>

namespace rocks {

// 주인 Actor 둘레 navmesh에 area를 칠하는 컴포넌트다(UE UNavModifierComponent — Docs/Design/
// EngineRuntime 42.4.2절). 주인의 충돌이 켜지고 navigation에 관여할 수
// 있는(CanEverAffectNavigation) 등록 Primitive마다 body 원소 하나가 돌린 상자 하나다(UE
// PopulateComponentBounds). 원소가 없으면 주인 위치 ± failsafeExtent 상자(주인 root 회전)다.
//
// area가 비면 Null(구멍 — UE 기본 UNavArea_Null), areaToReplace가 비면 바꾸기 없음이다. area가
// Default이고 바꾸기가 없으면 아무것도 칠하지 않는다. 모르는 이름·Null·LowHeight 바꾸기는 수집이
// Warning 뒤 이 컴포넌트를 뺀다.
//
// 사용 예:
//   auto modifier = world.AddComponent<NavModifierComponent>(door);
//   (void)world.With<NavModifierComponent>(modifier.Value(), [&](NavModifierComponent& value)
//       noexcept { value.SetArea(obstacleName); });
//
// 따라가기: 주인 root 변환과 주인 Primitive의 등록·해제·값 바뀜·추적 Moved를 따라 다음 navigation
// Tick에 다시 모은다(Navigation ND58). failsafeExtent·includeAgentHeight를 직접 고치면
// RefreshNavigationModifiers를 부른다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Nav Modifier", Category = "Navigation")
class ROCKS_NAVIGATION_API NavModifierComponent : public NavRelevantComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit NavModifierComponent(Allocator& allocator) noexcept;

    // 칠할 area 이름이다(비면 Null).
    Name Area() const noexcept {
        return area;
    }

    // 바뀌면 다시 모은다(UE SetAreaClass).
    void SetArea(Name value) noexcept;

    // 바꿀 area 이름이다(비면 바꾸기 없음 — 칠하기).
    Name AreaToReplace() const noexcept {
        return areaToReplace;
    }

    // 바뀌면 다시 모은다(UE SetAreaClassToReplace).
    void SetAreaToReplace(Name value) noexcept;

    // 주인 body 원소 상자(없으면 failsafe 상자)를 낸다(42.4.2절). 오류: NotFound(area 이름),
    // InvalidArgument(바꾸기 Null·LowHeight, 비유한 transform·크기, 음수 failsafeExtent),
    // OutOfMemory·Overflow, body 형상·표면 꺼내기 오류.
    Result<void> AppendNavigationModifiers(const NavModifierCollectContext& context,
                                           NavGeometry& out) const noexcept override;

    // 주인 root다(UE CalcAndCacheBounds의 root TransformUpdated 구독).
    ObjectHandle TransformSource() const noexcept override;

    // failsafe 상자 반 크기 기본값(cm)이다(UE FailsafeExtent 100, 100, 100).
    static constexpr double DefaultFailsafeExtent = 100.0;

    // 원소가 없을 때 쓰는 상자 반 크기(cm, 성분 유한 ≥ 0)다(UE FailsafeExtent).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Box half extent used when the owner has no collision elements.")
    Vec3d failsafeExtent =
        Vec3d(DefaultFailsafeExtent, DefaultFailsafeExtent, DefaultFailsafeExtent);
    // 칠하기 아래 넓힘에 agent 높이를 더한다(UE bIncludeAgentHeight — Navigation 2.7.2절).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Expands the painted volume downward by the agent height.")
    bool includeAgentHeight = true;

protected:
    // 칠할 area·바꿀 area 이름이다(파생 SplineNavModifierComponent도 쓴다 — 바꾸기는 setter로).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Navigation area painted around the owner; empty is Null (a hole).")
    Name area;
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Only this area is replaced when set; empty paints everything.")
    Name areaToReplace;
};

} // namespace rocks
