#include <UiFramework/Layout/DeferredBox.h>

namespace rocks::ui {

DeferredBox::DeferredBox(Allocator& allocator) noexcept : SizeBox(allocator) {
    // 하위 트리째 창 그리기 끝에 그린다(48.3절 — UE SPopup::OnPaint의 QueueDeferredPainting).
    SetPaintDeferral(PaintDeferral::Content);
}

Result<void> DeferredBox::Construct(const Args& args) noexcept {
    return args.content.AttachTo(*this);
}

} // namespace rocks::ui
