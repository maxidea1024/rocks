#pragma once

#include "../GalleryParts.h"
#include "BrowserModel.h"

#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui::gallery {

class BrowserView;

// 폴더 트리 행 높이다(트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float BrowserFolderRowHeight = 22.0f;

// 원본 패널 폴더 트리의 행이다(Docs/Design/UiToolkit 26.12절 — UE SPathView 폴더 행): 들여쓰기 +
// 펼침 화살표(단추 — 누름이 선택으로 가지 않는다) + 폴더 아이콘 + 이름.
class BrowserFolderRow final : public Element {
    ROCKS_UI_ELEMENT(BrowserFolderRow, Element)

public:
    BrowserFolderRow(Allocator& allocator, BrowserView& view) noexcept;
    ~BrowserFolderRow() noexcept override;

    Result<void> Initialize(GalleryContext& context) noexcept;
    Result<void> Bind(TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    uint64 Key() const noexcept;
    // 펼침 화살표다(UiFramework ExpanderArrow — 31.6절).
    ExpanderArrow* Expander() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // OS 파일 끌기다(36.10절 DT3): 폴더 행이면 그 폴더가 놓을 곳이다(BrowserView 판정).
    DragOverReply OnDragOver(const DragEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    bool OnDrop(const DragEvent& event) noexcept override;

private:
    Allocator& allocator_;
    BrowserView& view_;
    // OS 파일 끌기에서 이 행이 받은 폴더 id다(없으면 BrowserNoItem — Leave에서 지운다).
    uint32 dropFolder_ = BrowserNoItem;
    GalleryContext* context_ = nullptr;
    SharedPtr<ExpanderArrow> expander_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> name_;
    TableItem item_{};
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
