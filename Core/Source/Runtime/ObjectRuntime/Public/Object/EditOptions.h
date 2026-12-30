#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/EditCondition.h>

// 후보 함수 호출이다(Docs/Design/EditorMetadata 2.5절 Options — CU1e1, UE GetOptions). Inspector의
// 문자열·Name 콤보가 후보 목록을 얻는다. 편집 데이터 조합(ROCKS_WITH_EDITOR_DATA)에만 있다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks {

// meta.options 함수를 target의 대상마다 불러 후보 목록을 out에 채운다(out의 allocator로 복사).
// 멤버 함수는 대상 객체에, static 함수는 대상 없이 부른다(조회는 FindFunction(optionsType, options)
// — 기반 사슬). 결과는 Array<String> 또는 Array<Name>이고 Name은 Registry 이름 pool의 표시 문자열로
// 바꾼다. 여러 대상이면 첫 대상 순서를 지킨 교집합이다(UE와 같다). 같은 후보는 한 번만 둔다.
// target의 문맥 칸은 EvaluateEditCondition과 같다(ownerType·field·fieldPath는 쓰지 않는다).
//
// 오류: meta에 후보 함수가 없으면 NotFound, 문맥 포인터가 null·대상이 없음·struct 주인에 멤버 함수
// 호출은 InvalidArgument, 반환 형식이 두 배열이 아니면 TypeMismatch, Name 결과인데 Registry에 이름
// pool이 없으면 Unsupported, 그 밖에는 조회·호출·이름 lease의 오류와 함수 자신의 실패 코드, 할당
// 실패 OutOfMemory다. 실패하면 out은 비어 있다.
//
// 사용 예:
//   Array<String> choices(allocator);
//   if (auto called = CallEditOptions(target, *field.editor, choices); !called) { ... }
ROCKS_OBJECTRUNTIME_API Result<void> CallEditOptions(const EditConditionTarget& target,
                                                     const FieldEditorMeta& meta,
                                                     Array<String>& out) noexcept;

} // namespace rocks
#endif
