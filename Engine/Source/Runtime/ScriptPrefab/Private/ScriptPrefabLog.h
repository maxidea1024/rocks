#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptPrefab 모듈의 로그 범주다: `World.Spawn` 실패(에셋 id·엔진 오류·진단), bridge install 거부,
// 계약 위반 값.
inline constexpr LogCategory LogScriptPrefab{"ScriptPrefab"};

} // namespace rocks
