#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// PlayerScreenUi의 CVar(`ui.action_bar.ignore_opt_out` — Docs/Design/UiToolkit 51.7절
// "UG3b2 구현 세부" 6항)를 등록한다. RegisterInputIconSettings가 InputIconSettings와 함께 부른다(한
// 등록 입구 — 등록되지 않은 문맥은 둘 다 기본값이다). 오류: 문맥 등록 오류.
Result<void> RegisterPlayerScreenCVars(config::ConfigContext& context) noexcept;

} // namespace rocks
