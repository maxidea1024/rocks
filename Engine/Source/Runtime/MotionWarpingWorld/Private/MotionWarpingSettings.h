#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다(Docs/Design/MotionWarping 4.5절). 모듈의 RegisterSettings가 설정 파일을
// 읽기 전에 부른다. 오류: 등록 오류 그대로.
ROCKS_MOTIONWARPINGWORLD_API Result<void>
RegisterMotionWarpingSettings(config::ConfigContext& context) noexcept;

// 움직임을 고치는지다(motion_warping.enabled).
bool IsMotionWarpingEnabled() noexcept;

// 모든 MotionWarpingComponent를 그리는지다(motion_warping.debug_draw).
bool DrawsAllMotionWarps() noexcept;

// 그린 경로를 남겨 두는 게임 시간의 초다(motion_warping.debug_draw_ms).
double MotionWarpPathSeconds() noexcept;

} // namespace rocks
