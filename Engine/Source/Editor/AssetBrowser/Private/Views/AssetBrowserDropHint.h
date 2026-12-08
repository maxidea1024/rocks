#pragma once

#include <UiCore/DragOverReply.h>
#include <UiCore/DropHintState.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/DropTargetStyle.h>

namespace rocks::ui {

class Element;
class PaintList;
class UiHostServices;

} // namespace rocks::ui

namespace rocks::editor {

// 폴더 놓을 곳 행(트리 행·폴더 카드)의 놓기 표시다(Docs/Design/RocksStrata 22.5절 ST8a5c 2 — UE
// SAssetTreeItem·SAssetTileItem의 끌기 강조): 판정을 활성·거부 표시로 바꿔 쥐고, 행의
// OnPaintOverlay가 그린다. 판정은 본체(AssetBrowserView::DragOverFolder)가 한다. 행이 다른 항목에
// 다시 묶이면 Reset한다(목록이 행을 다시 쓴다).
//
// 사용 예(행):
//   ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override {
//       return hint_.Set(*this, view_.DragOverFolder(Key(), event));
//   }
class AssetBrowserDropHint {
public:
    // 판정을 표시로 바꾼다(Accept는 활성, Reject는 거부, Unhandled는 없음 — 바뀌면 owner paint를
    // 무효화한다). verdict를 그대로 돌려준다.
    ui::DragOverReply Set(ui::Element& owner, ui::DragOverReply verdict) noexcept;
    // 표시를 지운다(끌기가 나갔거나 놓았거나 행이 다시 묶임).
    void Reset(ui::Element& owner) noexcept;
    // 테마 "DropTarget" 스타일을 읽는다(없으면 기본).
    void ApplyStyles(const ui::UiHostServices& host) noexcept;
    Result<void> Paint(ui::PaintList& list, int32 layer,
                       const ui::Geometry& geometry) const noexcept;

    ui::DropHintState State() const noexcept {
        return state_;
    }

private:
    ui::DropTargetStyle style_{};
    ui::DropHintState state_ = ui::DropHintState::None;
};

} // namespace rocks::editor
