#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// Rocks Strata 셸의 로그 카테고리다(Docs/Design/RocksStrata 16장). 장치·렌더 lane·창 조립 실패와 셸
// self-test 결과를 남긴다.
//
// 사용 예:
//   Log::Error(LogEditorFramework, "The main window could not be created ({Error})", name);
inline constexpr LogCategory LogEditorFramework{"EditorFramework"};

// Sparks 저장 compile의 로그 카테고리다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D8 — 도구
// 출력 줄, 시작·끝, 감시 경고).
//
// 사용 예:
//   Log::Warning(LogSparksSave, "Sparks sources under {Directory} are not watched", directory);
inline constexpr LogCategory LogSparksSave{"SparksSave"};
// 레벨 편집 World의 Sparks session 소유자(ScriptRuntime 38-EI6f3b.ko.md 32.128절)다.
inline constexpr LogCategory LogSparksEdit{"SparksEdit"};

} // namespace rocks::editor
