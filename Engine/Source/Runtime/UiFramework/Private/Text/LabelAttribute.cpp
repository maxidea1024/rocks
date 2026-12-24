#include <UiFramework/Text/LabelAttribute.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogLabelAttribute{"UiFramework.LabelAttribute"};

} // namespace

LabelAttribute::LabelAttribute(Element& owner) noexcept : AttributeBinding(owner) {
}

void LabelAttribute::Bind(SharedPtr<TextLabel> label, SharedPtr<TextShaper> shaper, float fontSize,
                          Delegate<Text()>&& source) noexcept {
    label_ = Move(label);
    shaper_ = Move(shaper);
    fontSize_ = fontSize;
    source_ = Move(source);
    shown_ = Text();
    SetRegistered(label_ && shaper_ && source_.IsBound());
}

void LabelAttribute::EvaluateValue() noexcept {
    Text next = source_.Execute();
    if (next.IsEmpty() || shown_.IsIdentical(next)) {
        return;
    }

    // 실패해도 기억한다. 같은 글을 프레임마다 다시 묶어 같은 오류를 남기지 않는다.
    if (auto bound = BindPlainLabel(*label_, shaper_, next, fontSize_); !bound) {
        Log::Warning(LogLabelAttribute, "A label could not follow its text source ({Error})",
                     ErrorCodeName(bound.Error()));
    }

    shown_ = Move(next);
}

} // namespace rocks::ui
