#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationTimelineView;

// 이름을 고르는 하위 메뉴다(Docs/Design/AnimationComposition 13.16.7·13.16.9절). 메뉴 항목이 창보다
// 오래 남을 수 있으므로 함수는 가리키는 것을 약하게 쥔다.
struct AnimationTimelineNameMenu {
    Text label;
    Text toolTip{};
    bool isEnabled = true;
    // 고를 이름을 보일 순서로 더한다. 메뉴를 펼칠 때마다 부른다.
    Delegate<Result<void>(Array<String>&)> collect{};
    // 새 이름으로 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 Text다.
    Delegate<Text(StringView)> verify{};
    // 골랐다. 메뉴를 모두 닫은 뒤에 부른다. 창을 닫아도 된다.
    Delegate<void(StringView)> picked{};
};

// menu에 이름의 목록(AnimationNamePicker)이 든 하위 메뉴를 더한다. 타임라인의 오른쪽 메뉴와 줄의
// 단추로 여는 메뉴에서 쓴다. 오류: 묶지 않은 함수 InvalidArgument, 할당 실패. 이때 menu는 그대로다.
//
// 사용 예:
//   (void)AddAnimationTimelineNameMenu(menu, timeline, shaper, platform, allocator,
//                                      {.label = Text(AddCurveText), .collect = ...,
//                                       .verify = ..., .picked = ...});
Result<void> AddAnimationTimelineNameMenu(ui::MenuBuilder& menu,
                                          const SharedPtr<AnimationTimelineView>& timeline,
                                          const SharedPtr<ui::TextShaper>& shaper,
                                          const ui::Platform& platform, Allocator& allocator,
                                          AnimationTimelineNameMenu&& names) noexcept;

} // namespace rocks::editor
