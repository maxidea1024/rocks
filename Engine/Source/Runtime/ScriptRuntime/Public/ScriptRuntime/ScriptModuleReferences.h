#pragma once

#include <Base/Compiler.h>
#include <Core/Text/StringView.h>

// Sparks 모듈 사이 참조 판정이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D3 —
// reload의 순서 검사와 레벨 쿠킹 키의 import 닫힘이 함께 쓴다).
namespace rocks {

namespace sparks {
class BytecodeModule;
} // namespace sparks

// module이 경로 path 모듈의 선언(함수·타입·필드·이벤트·기반 클래스)을 참조하는지다. 다른 모듈 선언
// 참조의 표시 이름은 `<경로>:<이름>`이므로 그 접두를 본다(접두만 같은 다른 경로 — `A/B`와 `A/BC` —
// 는 아니다). 자기 경로는 참조로 보지 않는다(자기 선언은 접두가 없다).
//
// 사용 예:
//   if (ScriptModuleReferencesPath(derived, base.String(base.path))) { /* derived가 base를 import
//   */ }
ROCKS_SCRIPTRUNTIME_API bool ScriptModuleReferencesPath(const sparks::BytecodeModule& module,
                                                        StringView path) noexcept;

// 모듈 경로 하나를 아는지 답하는 함수다.
using ScriptModulePathQuery = bool (*)(void* context, StringView path) noexcept;

// module이 쓰는 다른 모듈의 경로 가운데 isKnown이 모르는 첫 경로다. 참조 표·기반 클래스·타입 표와
// 필드 타입의 `<경로>:` 접두를 타입 인자 안까지 본다. 모두 알면 빈 글자다. 결과는 module의 문자열
// 표를 가리킨다.
//
// 사용 예(외부 모듈의 의존 표 검사):
//   const StringView unknown = FindUnknownModuleReference(module, &IsListed, &table);
//   if (!unknown.IsEmpty()) { /* 표에 없는 모듈을 쓴다 */ }
ROCKS_SCRIPTRUNTIME_API StringView FindUnknownModuleReference(const sparks::BytecodeModule& module,
                                                              ScriptModulePathQuery isKnown,
                                                              void* context) noexcept;

} // namespace rocks
