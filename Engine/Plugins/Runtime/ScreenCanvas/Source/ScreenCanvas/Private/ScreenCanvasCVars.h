#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// screen_canvas.show_hit_areas를 등록한다. 오류: 문맥 등록 오류.
Result<void> RegisterScreenCanvasCVars(config::ConfigContext& context) noexcept;
// 눌림 영역의 테두리와 이름을 그린다(UE ShowDebug HitBox). 설정 문맥이 없으면 거짓이다.
bool ScreenCanvasShowsHitAreas() noexcept;

} // namespace rocks
