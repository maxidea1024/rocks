#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Meta/EditorMetadata.h>
#include <Object/RuntimeTypeOps.h>

// 편집 범위 소비 API다(Docs/Design/EditorMetadata 2.3절 규칙 5 — CU1e1). Inspector·붙여넣기·여러
// 대상 커밋·텍스트 가져오기가 같은 함수로 강제 범위(Min·Max)를 지킨다(EM-D4). 실행 중 쓰기·저장
// 로드·스크립트 쓰기는 자르지 않는다(규칙 6).
namespace rocks {

// value(단일 숫자 값 — 정수 8종·Float32·Float64)를 meta의 강제 범위 안으로 자른다. 끝 빼기
// (ExclusiveMin·ExclusiveMax)는 끝 바로 안의 값으로 자른다 — 정수는 ±1, 실수는 그 값 형식(Float32는
// float)에서 가장 가까운 안쪽 표현 값이다. 범위가 없거나 unset Optional 값(present 거짓)이면
// 그대로다. 값을 바꿨으면 참이다.
// UE의 float 경로처럼 문자열 왕복을 하지 않는다(정밀도를 잃지 않는다 — PHI:4231-4238).
//
// 오류: 값이 숫자가 아니거나 한정자 숫자 종류(Int·UInt·Float)가 값 종류와 맞지 않으면 TypeMismatch,
// 값이 NaN이거나 끝을 뺀 범위가 비면(끝 값이 형식 범위를 넘는 경우 포함) InvalidArgument. 실패하면
// value는 그대로다.
//
// 사용 예(Inspector 직접 입력 커밋):
//   FieldValue typed(allocator);  // 입력을 파싱한 값
//   if (auto clamped = ClampToEditRange(*field.editor, typed); !clamped) { /* 입력 거부 */ }
//   PathWrite(registry, access, target, path, typed);
ROCKS_OBJECTRUNTIME_API Result<bool> ClampToEditRange(const FieldEditorMeta& meta,
                                                      FieldValue& value) noexcept;

} // namespace rocks
