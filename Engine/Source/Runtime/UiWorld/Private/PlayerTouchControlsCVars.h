#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// PlayerTouchControls의 CVar(`input.always_show_touch_controls`·`input.default_touch_controls` —
// Docs/Design/TouchInput.ko.md 5.3절)를 등록한다. RegisterInputIconSettings가 함께 부른다(UiWorld의
// 한 등록 입구). 오류: 문맥 등록 오류.
Result<void> RegisterPlayerTouchControlsCVars(config::ConfigContext& context) noexcept;

} // namespace rocks
