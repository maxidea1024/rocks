#pragma once

#include <Core/Result.h>

// script session의 내장 시간 지원이다(Docs/Design/ScriptRuntime/22-EI5e.ko.md 26.2절 e-D3·D4): host
// 언어 함수 `Time.Delta`·`Time.FixedDelta`·`Time.UiDelta`·`Time.GameSeconds`·`Time.Frame`을
// runtime에 넣는다. 값은 부를 때 session의 SettingsWorld(묶인 World, 묶는 중이면 그 World)의
// 시계에서 읽는다. 상태가 없고 session을 함수 문맥으로 쓴다. 공개 API가 아니다.
namespace rocks {

class ScriptRuntime;
class ScriptSession;

namespace detail {

// runtime에 시간 언어 함수 다섯을 등록한다(BindWorld가 모듈 등록 전에 부른다 — session은
// runtime보다 오래 산다). 오류는 등록 오류다(이미 있음 AlreadyExists, 표 가득 CapacityExceeded,
// 할당 실패).
Result<void> InstallTimeSupport(ScriptRuntime& runtime, ScriptSession& session) noexcept;

} // namespace detail

} // namespace rocks
