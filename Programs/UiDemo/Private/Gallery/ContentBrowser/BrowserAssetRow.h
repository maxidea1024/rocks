#pragma once

#include "BrowserViewMode.h"

#include "../GalleryParts.h"

#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class InlineEditableText;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class BrowserView;

// 자산 보기 항목이다(Docs/Design/UiToolkit 26.12절 — UE SAssetTileItem·SAssetListItem). 타일은
// [큰 아이콘 / 이름 / 형식], 목록은 열 머리 열 배치를 따라 [아이콘 + 이름 | 형식 | 경로]다. 이름은
// 제자리 편집(선택된 항목을 다시 누르면 시작)이고, 저장 전이면 이름 뒤에 "*"를 둔다.
class BrowserAssetRow final : public Element {
    ROCKS_UI_ELEMENT(BrowserAssetRow, Element)

public:
    BrowserAssetRow(Allocator& allocator, BrowserView& view, BrowserViewMode mode) noexcept;
    ~BrowserAssetRow() noexcept override;

    Result<void> Initialize(GalleryContext& context, const SharedPtr<TextShaper>& shaper) noexcept;
    Result<void> Bind(TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    // 이 항목만 선택돼 있는지다(UE IsSelectedExclusively — 26.8절).
    bool IsRowSelected() const noexcept;
    uint64 Key() const noexcept;
    InlineEditableText* Label() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> ArrangeTile(const Geometry& geometry) noexcept;
    Result<void> ArrangeListRow(const Geometry& geometry) noexcept;

    Allocator& allocator_;
    BrowserView& view_;
    BrowserViewMode mode_;
    GalleryContext* context_ = nullptr;
    SharedPtr<Frame> icon_;
    SharedPtr<InlineEditableText> label_;
    SharedPtr<TextLabel> dirty_;
    SharedPtr<TextLabel> type_;
    SharedPtr<TextLabel> path_;
    TableItem item_{};
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
