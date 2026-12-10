#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 화면 공간 subsurface 산란을 푸는 방식이다(Docs/Design/Renderer 32.6절, UE
// ESubsurfaceImplementationTechniqueHint — EN/Classes/Engine/SubsurfaceProfile.h:13). 값은 UE와
// 같은 순서·같은 뜻이고 저장 형식이라 바꾸지 않는다.
namespace rocks::material {

ROCKS_ENUM()
enum class SubsurfaceImplementation : uint8 {
    // Burley 확산 profile을 적응 필터 중요도 표본(AFIS)으로 푼다(UE SIH_AFIS — 기본).
    Burley ROCKS_ENUMERATOR(DisplayName = "Adaptive Filtered Importance Sampling") = 0,
    // 가로·세로 두 번의 분리 커널로 푼다(UE SIH_Separable — 더 싸고 덜 정확하다).
    Separable = 1
};

} // namespace rocks::material
