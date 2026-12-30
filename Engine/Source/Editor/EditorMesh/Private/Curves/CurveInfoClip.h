#pragma once

#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NamePool;
class StringBuilderBase;

} // namespace rocks

// 클립보드로 옮기는 커브 정보다(Docs/Design/MeshEditor 17.11절 MX9g2 6).
namespace rocks::editor {

// curves를 클립보드에 둘 글로 쓴다(`rocksCurves` 판 번호로 시작하는 JSON). 오류: 이름 읽기의 오류,
// 할당 실패.
Result<void> WriteCurveInfoText(Span<const SkeletonCurveInfo> curves, NamePool& names,
                                StringBuilderBase& out) noexcept;

// text가 위 글로 보이는지다. 시작만 보므로 메뉴를 그릴 때마다 불러도 된다.
bool IsCurveInfoText(StringView text) noexcept;

// 글을 out에 읽는다(앞 내용은 버린다). 오류: 글이 아니거나 규칙에 어긋나거나 저장할 수 없는
// 이름이면 CorruptData, 다른 판은 Unsupported, 이름 풀의 오류, 할당 실패. 실패하면 out은 빈다.
//
// 사용 예:
//   Array<SkeletonCurveInfo> curves(allocator);
//   if (IsCurveInfoText(text) && ReadCurveInfoText(text, names, curves)) { ... }
Result<void> ReadCurveInfoText(StringView text, NamePool& names,
                               Array<SkeletonCurveInfo>& out) noexcept;

} // namespace rocks::editor
