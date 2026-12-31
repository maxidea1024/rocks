#include <ToolElements/ToolBars/OverlayAttribute.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogOverlayAttribute{"ToolElements.OverlayAttribute"};

} // namespace

OverlayAttribute::OverlayAttribute(Element& owner) noexcept : AttributeBinding(owner) {
}

void OverlayAttribute::Bind(SharedPtr<Frame> overlay, Vec2 size,
                            Delegate<ToolBarOverlay()>&& source) noexcept {
    overlay_ = Move(overlay);
    size_ = size;
    source_ = Move(source);
    const bool bound = overlay_ && source_.IsBound();
    SetRegistered(bound);
    if (bound) {
        Show(source_.Execute());
    }
}

void OverlayAttribute::EvaluateValue() noexcept {
    // 약하게 묶은 대상이 사라졌으면 보일 상태가 없으므로 겹침을 감춘다.
    const ToolBarOverlay next = source_.IsBound() ? source_.Execute() : ToolBarOverlay{};
    if (!(next == shown_)) {
        Show(next);
    }
}

void OverlayAttribute::Show(const ToolBarOverlay& next) noexcept {
    // 실패해도 기억한다. 같은 그림을 프레임마다 다시 넣어 같은 오류를 남기지 않는다.
    shown_ = next;
    const bool isShown = !(next.icon == VectorImageKey{});
    overlay_->SetVisibility(isShown ? Visibility::HitTestInvisible : Visibility::Collapsed);
    if (!isShown) {
        return;
    }

    StyleBrush brush = StyleBrush::SvgForeground(next.icon, size_);
    brush.fill = next.color;
    if (auto set = overlay_->SetStyleBrush(brush); !set) {
        Log::Warning(LogOverlayAttribute,
                     "A tool bar overlay could not follow its source ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::ui
