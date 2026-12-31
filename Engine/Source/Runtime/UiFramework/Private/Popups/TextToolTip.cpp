#include <UiFramework/Popups/TextToolTip.h>

#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

float ToolTipTextSize(const Element& context) noexcept {
    return context.FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle()).text.font.size;
}

Result<void> SetTextToolTip(Element& target, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, const Text& text) noexcept {
    // 보일 글자가 없는 Text(빈 Text·원문이 빈 Invariant — Text::IsEmpty)는 툴팁을 뗀다. 번역
    // 대상·Format·숫자 이력은 풀어 봐야 알므로 단다.
    if (text.IsEmpty()) {
        return target.SetToolTipFactory({});
    }

    if (!shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 문구를 쥐고(호출자 Text의 수명과 무관하다) 툴팁을 열 때 레이블에 묶는다 — 그 창의 언어로
    // 풀리고 언어가 바뀌면 다시 푼다.
    return target.SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda(
            [&allocator, &target, shaper,
             held = text.Clone()]() noexcept -> Result<SharedPtr<Element>> {
                return MakeTextToolTip(target, allocator, shaper, held);
            }),
        text);
}

Result<SharedPtr<Element>> MakeTextToolTip(const Element& owner, Allocator& allocator,
                                           const SharedPtr<TextShaper>& shaper,
                                           const Text& text) noexcept {
    if (!shaper) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = MakePlainLabel(allocator, shaper, text, ToolTipTextSize(owner));
    auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
    if (!label || !tip) {
        return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    auto constructed = tip.Value()->Construct({.text = label.Value()});
    return constructed ? Result<SharedPtr<Element>>::Success(tip.Value())
                       : Result<SharedPtr<Element>>::Failure(constructed.Error());
}

} // namespace rocks::ui
