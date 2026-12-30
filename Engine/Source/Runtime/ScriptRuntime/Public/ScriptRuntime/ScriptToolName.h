#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks {

// Sparks 클래스·enum·struct의 타입 도구 이름을 out에 붙인다(Docs/Design/ScriptRuntime 10절):
// `<모듈 경로>.<타입 이름>`. 경로의 `/`는 `.`이 되고, 확장자 `.spark`는 뗀다. 식별자가 될 수 없는
// 글자는 `_`이고 숫자로 시작하는 마디 앞에는 `_`를 붙인다. 결과는 IsTypeToolName 규칙을 지킨다.
// 설정과 레벨 파일이 클래스를 이 이름으로 가리킨다.
//
// 사용 예:
//   StringBuilder<128> name(allocator);
//   AppendScriptToolName(name, "Ai/Director.spark", "Arena");   // "Ai.Director.Arena"
//
// 할당 실패는 out.HasFailed()로 본다.
ROCKS_SCRIPTRUNTIME_API void AppendScriptToolName(StringBuilderBase& out, StringView path,
                                                  StringView typeName) noexcept;

} // namespace rocks
