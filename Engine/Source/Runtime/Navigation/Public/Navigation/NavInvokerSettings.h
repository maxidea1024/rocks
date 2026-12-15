#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

// invoker tile 생성 반경 기본값(cm)이다(UE UNavigationInvokerComponent TileGenerationRadius).
inline constexpr double NavInvokerDefaultGenerationRadius = 3000.0;
// invoker tile 지움 반경 기본값(cm)이다(UE TileRemovalRadius).
inline constexpr double NavInvokerDefaultRemovalRadius = 5000.0;
// invoker 반경 상한(cm)이다(UE 컴포넌트 ClampMax).
inline constexpr double NavInvokerMaxRadius = 6400000.0;
// 모든 agent를 고르는 마스크다(UE FNavAgentSelector 기본).
inline constexpr uint32 NavInvokerAllAgents = NumericLimits<uint32>::Max();

// invoker 반경이 받아들일 수 있는 값인지다(0 이상 유한, NavInvokerMaxRadius 이하 — Docs/Design/
// Navigation 4.10절 NV4c, UE는 clamp — 4.4절 차이 23).
inline bool NavInvokerRadiusValid(double radius) noexcept {
    return math::IsFinite(radius) && radius >= 0.0 && radius <= NavInvokerMaxRadius;
}

// invoker 하나의 입력 값이다(Docs/Design/Navigation 4.10절 NV4c — UE FNavigationInvoker).
// NavigationWorldSubsystem::RegisterNavigationInvoker에 넘긴다. 활성 tile 모드에서 tile 중심과
// invoker의 XY 거리가 generationRadius 안인 tile을 짓고, removalRadius 밖으로 나간 tile을 지운다
// (그 사이 tile은 그대로 둔다).
// 예: NavInvokerSettings{.generationRadius = 2000.0, .removalRadius = 4000.0,
//                         .supportedAgents = 1u << 0}  // 설정 agent 0만.
struct NavInvokerSettings {
    // tile을 짓는 반경(cm)이다. 0 이상 유한, NavInvokerMaxRadius 이하.
    double generationRadius = NavInvokerDefaultGenerationRadius;
    // 지은 tile을 지우는 반경(cm)이다. 0 이상 유한, NavInvokerMaxRadius 이하. generationRadius보다
    // 작으면 등록이 generationRadius로 올린다(UE 규칙).
    double removalRadius = NavInvokerDefaultRemovalRadius;
    // bit i가 설정 agent i다(NavigationSettings::supportedAgents 순서 — 비면 agent 0 하나).
    uint32 supportedAgents = NavInvokerAllAgents;
};

} // namespace rocks
