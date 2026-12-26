#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ClassRef.h>

namespace rocks {

class ScriptProgram;
class TypeRegistry;

// 프로그램의 Sparks 클래스를 글자로 찾는다(PendingClassSource — Docs/Design/ScriptRuntime/
// 54-EI11.ko.md 54.8절 11c-D4). 등록하지 않고 bytecode의 클래스 표만 본다. text는 도구 이름
// (`<모듈 경로>.<클래스>`)이나 TypeId 텍스트이고, 클래스는 base(types에 등록된 클래스) 자신이거나
// 파생이어야 한다. 기반 사슬은 프로그램 안에서 엔진 기반까지 따라간 뒤 types로 본다. 안정 ID가
// 발급되지 않은 클래스는 없는 것이다(등록할 수 없다). 오류는 PendingClassSource와 같다.
Result<TypeId> FindScriptProgramClass(Allocator& allocator, const ScriptProgram& program,
                                      TypeRegistry& types, StringView text, TypeId base,
                                      ClassReferenceTextFailure& why) noexcept;

} // namespace rocks
