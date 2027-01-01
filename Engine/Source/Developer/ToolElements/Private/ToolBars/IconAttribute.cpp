#include <ToolElements/ToolBars/IconAttribute.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogIconAttribute{"ToolElements.IconAttribute"};

} // namespace

IconAttribute::IconAttribute(Element& owner) noexcept : AttributeBinding(owner) {
}

void IconAttribute::Bind(SharedPtr<Frame> icon, Vec2 size, VectorImageKey shown,
                         Delegate<VectorImageKey()>&& source) noexcept {
    icon_ = Move(icon);
    size_ = size;
    shown_ = shown;
    source_ = Move(source);
    SetRegistered(icon_ && source_.IsBound());
}

void IconAttribute::EvaluateValue() noexcept {
    // 약하게 묶은 대상이 사라졌으면 앞 아이콘이 남는다.
    const VectorImageKey next = source_.IsBound() ? source_.Execute() : VectorImageKey{};
    if (next == VectorImageKey{} || next == shown_) {
        return;
    }

    // 실패해도 기억한다. 같은 아이콘을 프레임마다 다시 넣어 같은 오류를 남기지 않는다.
    shown_ = next;
    if (auto set = icon_->SetStyleBrush(StyleBrush::SvgForeground(next, size_)); !set) {
        Log::Warning(LogIconAttribute, "A tool bar icon could not follow its source ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::ui
