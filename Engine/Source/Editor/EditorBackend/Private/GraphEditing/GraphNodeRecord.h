#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/PropertyPath.h>

// 노드 속성 Record의 필드 하나를 견주고 옮긴다(Docs/Design/MaterialEditor 7.3절 — 되돌리기 화살표).
// path는 속성 struct 안의 멤버 사슬이다(선택자 없는 단계 — 중첩 struct는 안쪽 필드까지 내려간다).
namespace rocks::editor::detail {

// 두 Record에서 path의 값이 같은지다(둘 다 없으면 같다). 오류: 빈 path·선택자 있는 단계
// InvalidArgument, Record 손상 CorruptData, 중간 단계가 struct가 아님 TypeMismatch, 할당 실패.
Result<bool> SameGraphNodeField(Allocator& allocator, Span<const uint8> left,
                                Span<const uint8> right, Span<const PathStep> path) noexcept;

// record에서 path의 값만 source의 값으로 바꾼 Record를 out에 쓴다. 나머지 필드와 순서는 그대로다.
// 두 Record의 struct와 버전이 같아야 한다. source에 그 필드가 없으면 뺀다(없는 필드는 기본값이다).
//
// 오류: struct나 버전이 다름 TypeMismatch, 중간 단계의 struct가 한쪽에 없음 NotFound, 그 밖은
// SameGraphNodeField와 같다. 실패하면 out은 그대로다.
Result<void> CopyGraphNodeField(Allocator& allocator, Span<const uint8> record,
                                Span<const uint8> source, Span<const PathStep> path,
                                Array<uint8>& out) noexcept;

} // namespace rocks::editor::detail
