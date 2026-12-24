#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// ui.accessibility.* 설정 변수다(Docs/Design/UiToolkit 53.14.5절). UiWindowHost 모듈의
// RegisterSettings가 등록하고, 설정 문맥이 묶인 게임 스레드에서 읽는다.
// - ui.accessibility.enabled(기본 true, UE Accessibility.Enable): 거짓이면 화면 판독기와 UI 자동화
//   도구의 질문에 답하지 않는다.
//
// 사용 예(창 묶음이 창마다 읽는다):
//   windows.SetAccessibilityEnabledSource(
//       Delegate<bool()>::CreateStatic(&ReadUiAccessibilityEnabled));
namespace rocks::ui {

// 위 변수를 등록한다(모듈 RegisterSettings가 부르고, 설정 문맥을 직접 만드는 시험도 부른다). 같은
// 문맥에 다시 부르면 멱등이다.
ROCKS_UIWINDOWHOST_API Result<void>
RegisterUiAccessibilitySettings(config::ConfigContext& context) noexcept;

// ui.accessibility.enabled를 읽는다. 설정 문맥이 묶인 스레드에서만 부른다(아니면 Fatal —
// CVar::Get 계약).
ROCKS_UIWINDOWHOST_API bool ReadUiAccessibilityEnabled() noexcept;

} // namespace rocks::ui
