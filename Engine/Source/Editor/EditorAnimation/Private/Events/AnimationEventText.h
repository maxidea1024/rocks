#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class StringBuilderBase;

} // namespace rocks

// 클립보드로 옮기는 이벤트들의 글이다(Docs/Design/AnimationComposition 13.16.7절).
namespace rocks::editor {

struct AnimationCopiedEvents {
    explicit AnimationCopiedEvents(Allocator& allocator) noexcept : events(allocator) {
    }

    // 이벤트가 있던 에셋이다.
    AssetId source{};
    // 시간과 트랙은 그 에셋의 것이다.
    Array<ClipEvent> events;
};

// 한 번에 옮길 수 있는 이벤트의 수다. 잘못된 글이 메모리를 끝없이 쓰지 않게 한다.
inline constexpr usize MaxCopiedAnimationEvents = 4096;

// copied를 `rocksAnimationEvents` 판 번호로 시작하는 JSON으로 쓴다. 설정도 든다. 하나라도 쓸 수
// 없으면 실패하고, 그때 out에는 앞부분이 남을 수 있다. 오류: 비었거나 너무 많음, 유한하지 않거나
// 음수인 값 InvalidArgument, 글로 쓸 수 없는 설정(경로가 있는 약한 참조) Unsupported, 할당 실패.
Result<void> WriteAnimationEventText(EditorPackageSet& packages, AnimationCopiedEvents& copied,
                                     StringBuilderBase& out) noexcept;

// text가 위 글로 보이는지다. 시작만 보므로 메뉴를 그릴 때마다 불러도 된다. 다른 판이어도 참이다.
bool IsAnimationEventText(StringView text) noexcept;

// 글을 읽어 out에 쓴다. 앞의 내용은 버린다. 모르는 설정의 종류나 필드가 있어도 실패하고 첫 까닭을
// Warning으로 남긴다. 트랙이 있는지는 보지 않는다. 오류: 글이 아니거나 읽지 못한 값이 있음
// CorruptData, 다른 판 Unsupported, 할당 실패. 실패하면 out은 비어 있다.
//
// 사용 예:
//   AnimationCopiedEvents copied(allocator);
//   auto read = ReadAnimationEventText(packages, clipboard, copied);
Result<void> ReadAnimationEventText(EditorPackageSet& packages, StringView text,
                                    AnimationCopiedEvents& out) noexcept;

} // namespace rocks::editor
