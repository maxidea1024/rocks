#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 엔진 기본 터치 조작 에셋이다(스틱 둘 — `input.default_touch_controls`의 기본값). 늘 쿠킹된다
// (Engine/Config/EngineContent.json5).
inline constexpr char EngineDefaultTouchControlsPath[] = "/Engine/Input/DefaultTouchControls";

// PlayerTouchControls의 CVar(`input.always_show_touch_controls`·`input.default_touch_controls` —
// Docs/Design/TouchInput.ko.md 5.3절)를 등록한다. RegisterInputIconSettings가 함께 부른다(UiWorld의
// 한 등록 입구). 오류: 문맥 등록 오류.
ROCKS_UIWORLD_API Result<void>
RegisterPlayerTouchControlsCVars(config::ConfigContext& context) noexcept;

} // namespace rocks
