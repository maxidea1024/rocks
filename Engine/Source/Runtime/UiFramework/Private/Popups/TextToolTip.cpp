#include <UiFramework/Popups/TextToolTip.h>

#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

Result<void> SetTextToolTip(Element& target, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, const Text& text) noexcept {
    // 빈 Text와 원문이 빈 값(FromValue(""))은 툴팁을 뗀다. 원문 형태가 없는 Text(Format·숫자
    // 이력)는 풀어 봐야 알므로 단다.
    TextPersistentView view;
    if (!text.IsValid() || (text.TryGetPersistentForm(view) && view.source.IsEmpty())) {
        return target.SetToolTipFactory({});
    }

    if (!shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 문구를 쥐고(호출자 Text의 수명과 무관하다) 툴팁을 열 때 레이블에 묶는다 — 그 창의 언어로
    // 풀리고 언어가 바뀌면 다시 푼다.
    return target.SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda(
            [&allocator, shaper, held = text.Clone()]() noexcept -> Result<SharedPtr<Element>> {
                auto label =
                    MakePlainLabel(allocator, shaper, held, DefaultToolTipStyle().text.font.size);
                auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
                if (!label || !tip) {
                    return Result<SharedPtr<Element>>::Failure(!label ? label.Error()
                                                                      : tip.Error());
                }

                auto constructed = tip.Value()->Construct({.text = label.Value()});
                return constructed ? Result<SharedPtr<Element>>::Success(tip.Value())
                                   : Result<SharedPtr<Element>>::Failure(constructed.Error());
            }),
        text);
}

} // namespace rocks::ui
