#pragma once

#include <Core/Result.h>

// script session의 내장 CVar 지원이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D3): 리터럴
// 공급자 `CVarRef`(`CVar("x")`), host 언어 함수 `CVarRef.Value`·`CVars.Find`, host 값 종류 CVar를
// runtime에 넣는다. 함수 문맥은 session이고 설정 문맥·범위는 session의 SettingsWorld가 정한다.
// 공개 API가 아니다.
namespace rocks {

class ScriptRuntime;
class ScriptSession;

namespace detail {

// BindWorld가 모듈 등록 전에 부른다. 등록 실패는 그 오류다(원인은 runtime 로그).
Result<void> InstallScriptCVars(ScriptSession& session, ScriptRuntime& runtime) noexcept;

} // namespace detail

} // namespace rocks
