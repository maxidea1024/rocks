#pragma once

#include "NavDebugDrawOptions.h"
#include "NavDebugLabelOptions.h"

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class World;

namespace config {
class ConfigContext;
} // namespace config

} // namespace rocks

namespace rocks::navigation {

// CVar navigation.draw_agent가 모든 agent를 뜻하는 값이다.
inline constexpr int32 NavDrawAllAgents = -1;

// CVar navigation.draw와 navigation.draw_*의 값이다.
struct NavDebugConfig {
    bool enabled = false;
    int32 agent = 0;
    NavDebugDrawOptions options;
    // 다시 짓는 tile을 붉게 그린다.
    bool rebuilding = false;
    // 붙은 tile을 붉게 두는 시간(초)이다.
    double rebuiltSeconds = 0.0;
    // 수집한 입력 형상을 그린다.
    bool geometry = false;
    // nav element 색인의 요소 상자를 그린다.
    bool elements = false;
    // navmesh에 붙이는 글자와 화면 요약이다.
    NavDebugLabelOptions labels;
    bool information = false;
};

// 콘솔 영역 navigation과 디버그 표시 CVar를 등록한다(Docs/Design/Navigation 9.5절). 시험이 자기
// 설정 문맥에 등록하려고 내보낸다.
ROCKS_NAVIGATION_API Result<void> RegisterNavDebugConfig(config::ConfigContext& context) noexcept;

// world에서 지금 쓰는 값이다. 설정 문맥이 없는 World는 꺼져 있다.
NavDebugConfig ReadNavDebugConfig(World& world) noexcept;

// 게임플레이 디버거의 Navmesh 항목이 쓰는 값이다(Docs/Design/GameplayDebugger 4.5절).
struct NavDebuggerConfig {
    // 가운데 tile에서 바깥으로 보이는 겹의 수다. 1이면 3 × 3이다.
    int32 rings = 1;
    // 기본 filter가 지나지 못하는 다각형과 link를 검게 그린다.
    bool forbidden = false;
};

// 설정 문맥이 없는 World는 기본값이다.
NavDebuggerConfig ReadNavDebuggerConfig(World& world) noexcept;

} // namespace rocks::navigation
