#pragma once

#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 굽기 중요도 볼륨 역할 컴포넌트다(UE ALightmassImportanceVolume — Docs/Design/Ignis 4.1·14.8.2절).
// 영역은 부착 부모 ShapeComponent의 world 형상이다(LightBakeVolumeShapeOf — PostProcess·리버브 존과
// 같은 역할 컴포넌트 규칙). 굽기 추출이 볼륨 라이트맵 범위와 장면 경계로 쓴다. 값·런타임 동작이
// 없다(런타임 렌더러는 쓰지 않는다).
//
// 배치는 보통 LightBakeImportanceVolume Actor(root BoxComponent + 이 컴포넌트)로 한다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Light Bake Importance Volume", HiddenInPicker)
class ROCKS_WORLD_API LightBakeImportanceVolumeComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit LightBakeImportanceVolumeComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator) {
    }
};

} // namespace rocks
