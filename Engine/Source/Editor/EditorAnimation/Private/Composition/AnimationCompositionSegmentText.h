#pragma once

#include <Animation/Composition/AnimationCompositionSegment.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class StringBuilderBase;

} // namespace rocks

// 클립보드로 옮기는 세그먼트들의 글이다(Docs/Design/AnimationComposition 13.14.6절).
namespace rocks::editor {

// 글로 옮긴 세그먼트다. value의 clip은 쓰지 않는다.
struct AnimationCompositionCopiedSegment {
    AssetId clip{};
    AnimationCompositionSegment value{};
};

// 한 번에 옮길 수 있는 세그먼트의 수다. 잘못된 글이 메모리를 끝없이 쓰지 않게 한다.
inline constexpr usize MaxCopiedAnimationCompositionSegments = 4096;

// segments를 순서대로 `rocksAnimationCompositionSegments` 판 번호로 시작하는 JSON으로 쓴다. 오류:
// 비었거나 너무 많음, 빈 clip, 유한하지 않은 값 InvalidArgument, 할당 실패.
Result<void>
WriteAnimationCompositionSegmentText(Span<const AnimationCompositionCopiedSegment> segments,
                                     StringBuilderBase& out) noexcept;

// text가 위 글로 보이는지다. 시작만 보므로 메뉴를 그릴 때마다 불러도 된다. 다른 판이어도 참이다.
bool IsAnimationCompositionSegmentText(StringView text) noexcept;

// 글을 읽어 out에 쓴다. 앞의 내용은 버린다. 값의 규칙(구간, 배율, 반복)은 보지 않는다. 붙일 때
// 초안이 본다. 오류: 글이 아니거나 빠진 칸이 있음 CorruptData, 다른 판 Unsupported, 할당 실패.
// 실패하면 out은 비어 있다.
//
// 사용 예:
//   Array<AnimationCompositionCopiedSegment> copied(allocator);
//   auto read = ReadAnimationCompositionSegmentText(clipboard, copied);
Result<void>
ReadAnimationCompositionSegmentText(StringView text,
                                    Array<AnimationCompositionCopiedSegment>& out) noexcept;

} // namespace rocks::editor
