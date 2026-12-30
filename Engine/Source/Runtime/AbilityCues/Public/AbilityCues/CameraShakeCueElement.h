#pragma once

#include <AbilityCues/CueElement.h>
#include <AbilityCues/CueStrength.h>
#include <Core/Memory/Allocator.h>
#include <Gameplay/Camera/Shakes/CameraShakeDefinition.h>
#include <Gameplay/Camera/Shakes/CameraShakePlaySpace.h>
#include <Meta/Annotations.h>

namespace rocks {

// 카메라를 흔드는 항목이다(UE FGameplayCueNotify_CameraShakeInfo — Docs/Design/Abilities 8.4절).
// 이 컴퓨터의 플레이어만 흔든다. 끝나지 않는 흔들림은 켜 두는 목록에만 둔다. 끌 때 패턴의
// blendOutTime에 걸쳐 잦아든다.
//
// 예(맞은 사람만 짧게): shake의 패턴 하나에 duration = 0.3, strength = {0.2, 1}
// 예(폭발): everyPlayer = true, innerRadius = 300, outerRadius = 2000
ROCKS_CLASS(DisplayName = "Camera Shake")
class ROCKS_ABILITYCUES_API CameraShakeCueElement final : public CueElement {
    ROCKS_GENERATED_BODY()

public:
    explicit CameraShakeCueElement(Allocator& allocator) noexcept;
    ~CameraShakeCueElement() noexcept;

    Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Camera Shake") CameraShakeDefinition shake;
    // 흔들림의 배율이다. 0이면 흔들지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Camera Shake") CueStrength strength {};
    // 카메라 축이나 월드 축이다. UserDefined는 쓰지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Camera Shake")
    CameraShakePlaySpace playSpace = CameraShakePlaySpace::CameraLocal;
    // 켜면 Pawn을 조종하는 모든 플레이어를 흔들고, 항목의 자리에서 Pawn까지의 거리로 줄인다. 끄면
    // 대상을 조종하는 플레이어만 흔들고 거리는 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Every Player") bool everyPlayer = false;
    // 이 거리(cm) 안은 줄지 않는다. 둘 다 0이면 거리를 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Every Player", Min = 0) double innerRadius = 0.0;
    // 이 거리(cm)에서 0이 된다. innerRadius보다 크지 않으면 innerRadius에서 끊긴다.
    ROCKS_PROPERTY(Edit, Category = "Every Player", Min = 0) double outerRadius = 0.0;
    // 두 반경 사이에서 줄어드는 지수다. 0보다 크다. 1이면 고르게 준다.
    ROCKS_PROPERTY(Edit, Category = "Every Player") double falloff = 1.0;
};

} // namespace rocks
