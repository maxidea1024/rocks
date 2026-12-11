#pragma once

#include <Base/Types.h>

namespace rocks {

// agent의 회피 품질이다(Docs/Design/Navigation 7.3절 — UE ECrowdAvoidanceQuality). 값이 회피 설정
// 번호다(NavCrowdSettings::avoidanceConfigs 칸 0–3 — 엔진 기본은 표본 11·22·45·66개).
enum class NavCrowdAvoidanceQuality : uint8 {
    Low,
    Medium,
    Good,
    High
};

} // namespace rocks
