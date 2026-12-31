#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationTimelineView;

// 타임라인의 오른쪽 메뉴 안에 놓는 숫자 칸의 값이다(Docs/Design/AnimationComposition 13.14.6절).
struct AnimationTimelineMenuNumber {
    Text label;
    // 비어 있으면 고른 것들의 값이 다른 것이다. "Multiple Values"를 보인다.
    Optional<double> value{};
    double minimum = 0.0;
    double maximum = 0.0;
    // 보일 소수 자리의 상한이다. 0이면 정수다.
    int32 digits = 0;
    // 보이던 것과 다른 값을 확정했다. 고치면서 창이 닫혀도 된다.
    Delegate<void(double)> onTyped{};
};

// menu에 숫자 칸을 더한다. 글로만 고친다. 끌거나 굴릴 때마다 실행 취소 단계가 생기지 않기 위해서다.
// 확정할 때 한 번 알리고, Enter면 timeline의 메뉴를 닫는다. 다른 칸의 값이 옛것이 되기 때문이다.
// 실패하면 menu는 그대로다. 오류: 비유한 값이나 뒤집힌 범위 InvalidArgument, 할당 실패.
//
// 사용 예:
//   (void)AddAnimationTimelineMenuNumber(menu, timeline, shaper, platform, allocator,
//                                        {.label = Text(TimeText), .value = 1.5, .maximum = 2.5,
//                                         .digits = 4, .onTyped = ...});
Result<void> AddAnimationTimelineMenuNumber(ui::MenuBuilder& menu,
                                            const SharedPtr<AnimationTimelineView>& timeline,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            const ui::Platform& platform, Allocator& allocator,
                                            AnimationTimelineMenuNumber&& number) noexcept;

} // namespace rocks::editor
