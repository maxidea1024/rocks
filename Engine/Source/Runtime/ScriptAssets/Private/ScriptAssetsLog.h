#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptAssets 모듈의 로그 범주다: 로드 실패(에셋 id·엔진 오류), bridge install 거부, 계약 위반
// 값.
inline constexpr LogCategory LogScriptAssets{"ScriptAssets"};

} // namespace rocks
