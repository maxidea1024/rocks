#include <UiFramework/Popups/TextToolTip.h>

#include <Core/Text/String.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

Result<void> SetTextToolTip(Element& target, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, StringView text) noexcept {
    if (text.IsEmpty()) {
        return target.SetToolTipFactory({});
    }

    if (!shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 글자는 복사해 쥔다(호출자 글자의 수명과 무관하다).
    auto owned = SharedPtr<String>::TryMake(allocator, allocator);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    if (auto assigned = owned.Value()->TryAssign(text); !assigned) {
        return assigned;
    }

    SharedPtr<String> copy = owned.Value();
    return target.SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda([&allocator, shaper,
                                               copy]() noexcept -> Result<SharedPtr<Element>> {
            auto label = MakePlainLabel(allocator, shaper, Text::FromValue(copy->View()),
                                        DefaultToolTipStyle().text.font.size);
            auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
            if (!label || !tip) {
                return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
            }

            auto constructed = tip.Value()->Construct({.text = label.Value()});
            return constructed ? Result<SharedPtr<Element>>::Success(tip.Value())
                               : Result<SharedPtr<Element>>::Failure(constructed.Error());
        }),
        text);
}

} // namespace rocks::ui
