#pragma once

#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 굽기 portal 컴포넌트다(UE ULightmassPortalComponent — Docs/Design/Ignis 4.1·7.4.2·14.8.2절). 자기
// world 변환(축척 포함)을 단위 상자(반폭 1)에 건 영역이 창문 같은 하늘 입구다. 굽기가 하늘 표본을
// 이 영역 쪽으로 모은다. UE도 변환 행렬을 그대로 내보낸다(Lightmass.cpp:764–766). 값·런타임
// 동작이 없다.
//
// 배치는 보통 LightBakePortal Actor(root가 이 컴포넌트, 기본 축척 (10, 100, 100))로 한다. 편집
// 화면의 상자 선(UE PreviewBox)은 Strata가 그린다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Light Bake Portal", HiddenInPicker)
class ROCKS_WORLD_API LightBakePortalComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 영역 단위 상자의 반폭이다(world 변환을 이 상자에 건다).
    static constexpr double UnitHalfExtent = 1.0;

    explicit LightBakePortalComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }
};

} // namespace rocks
