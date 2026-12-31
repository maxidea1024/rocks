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
    if (const ToolBarOverlay next = source_.Execute(); !(next == shown_)) {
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
