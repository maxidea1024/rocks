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

// 클립보드로 옮기는 본 소켓이다(Docs/Design/MeshEditor 17.7절 5).
namespace rocks::editor {

struct SkeletonSocketClipEntry {
    // 스켈레톤의 소켓이다(아니면 메시의 것이다).
    bool onSkeleton = false;
    BoneSocket socket{};
};

// sockets를 클립보드에 둘 글로 쓴다(`rocksBoneSockets` 판 번호로 시작하는 JSON). 수는 그대로
// 되돌아온다. 오류: 유한하지 않은 값 InvalidArgument, 이름 읽기의 오류, 할당 실패.
Result<void> WriteSkeletonSocketText(Span<const SkeletonSocketClipEntry> sockets, NamePool& names,
                                     StringBuilderBase& out) noexcept;

// text가 위 글로 보이는지다. 시작만 보므로 메뉴를 그릴 때마다 불러도 된다.
bool IsSkeletonSocketText(StringView text) noexcept;

// 글을 out에 읽는다(앞 내용은 버린다). 오류: 글이 아니거나 규칙에 어긋나면 CorruptData, 다른 판은
// Unsupported, 이름 풀의 오류, 할당 실패. 실패하면 out은 빈다.
//
// 사용 예:
//   Array<SkeletonSocketClipEntry> sockets(allocator);
//   if (IsSkeletonSocketText(text) && ReadSkeletonSocketText(text, names, sockets)) { ... }
Result<void> ReadSkeletonSocketText(StringView text, NamePool& names,
                                    Array<SkeletonSocketClipEntry>& out) noexcept;

} // namespace rocks::editor
