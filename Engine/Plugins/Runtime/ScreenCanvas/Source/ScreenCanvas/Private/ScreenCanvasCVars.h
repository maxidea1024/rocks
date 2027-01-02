#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// screen_canvas.show_hit_areas를 등록한다. 오류: 문맥 등록 오류.
ROCKS_SCREENCANVAS_API Result<void>
RegisterScreenCanvasCVars(config::ConfigContext& context) noexcept;
// 눌림 영역의 테두리와 이름을 그리는지다(UE ShowDebug HitBox). 화면을 그리는 스레드는 설정 문맥에
// 묶여 있어야 한다. 게임 스레드는 문맥을 띄울 때 묶인다.
bool ScreenCanvasShowsHitAreas() noexcept;

} // namespace rocks
