#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptWorld 모듈의 로그 범주다: session 묶기·풀기의 거부 사유, Start 완료 전달 실패, 남은 VM
// 요청.
inline constexpr LogCategory LogScriptWorld{"ScriptWorld"};

// EndWorld 때 World가 끝났는데도 script instance가 붙어 있었다(bridge 버그 — hook 없이 뗐다).
inline constexpr char DiagScriptInstancesLeftAtEndWorld[] = "ScriptInstancesLeftAtEndWorld";

} // namespace rocks
