#include "AssetBrowserDropHint.h"

#include <UiCore/Element.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/DragDrop/DropHintPaint.h>

namespace rocks::editor {

namespace {

// 테마의 놓을 곳 스타일 이름이다(UiToolkit 36.10절).
constexpr StringView DropTargetStyleName = "DropTarget";

} // namespace

ui::DragOverReply AssetBrowserDropHint::Set(ui::Element& owner,
                                            ui::DragOverReply verdict) noexcept {
    const ui::DropHintState state = verdict == ui::DragOverReply::Accept ? ui::DropHintState::Active
                                    : verdict == ui::DragOverReply::Reject
                                        ? ui::DropHintState::Rejected
                                        : ui::DropHintState::None;
    if (state_ != state) {
        state_ = state;
        owner.InvalidatePaint();
    }

    return verdict;
}

void AssetBrowserDropHint::Reset(ui::Element& owner) noexcept {
    (void)Set(owner, ui::DragOverReply::Unhandled);
}

void AssetBrowserDropHint::ApplyStyles(const ui::UiHostServices& host) noexcept {
    const ui::DropTargetStyle* style = host.FindStyle<ui::DropTargetStyle>(DropTargetStyleName);
    style_ = style ? *style : ui::DefaultDropTargetStyle();
}

Result<void> AssetBrowserDropHint::Paint(ui::PaintList& list, int32 layer,
                                         const ui::Geometry& geometry) const noexcept {
    return ui::PaintDropHint(list, layer, geometry, state_, style_);
}

} // namespace rocks::editor
