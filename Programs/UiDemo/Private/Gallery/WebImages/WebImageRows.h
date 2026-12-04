#pragma once

#include "WebImageCatalog.h"
#include "WebImageItem.h"

#include <UiFramework/Lists/TableRowSource.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui {

class TileView;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 웹 이미지 견본 격자의 행 공급자다(Docs/Design/UiToolkit 16장 Web Images 탭). 칸마다
// WebImageItem 하나를 두고, 보이는 칸만 카드를 붙인다. 진행 상태는 WebImagesPage가 바꾼다.
//
// 사용 예:
//   auto rows = SharedPtr<WebImageRows>::TryMake(allocator, context, catalog);
//   (void)rows.Value()->items.TryResize(catalog.Size());
//   auto grid = MakeWebImageGrid(context, rows.Value());
class WebImageRows final : public TableRowSource {
public:
    // catalog는 이 객체보다 오래 살아야 한다(정적 목록).
    WebImageRows(GalleryContext& context, Span<const WebImageSample> catalog) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void ReleaseRow(Element& row, TableItem item) noexcept override;

    // 칸 index의 그림을 바꾼다(빈 image는 자리 보기). 붙이기 실패는 이전 그림을 되돌리고 그 오류다.
    Result<void> Show(usize index, const SharedPtr<RemoteImageView>& image) noexcept;
    // 칸 index의 상태 글·색을 바꾼다(같으면 아무것도 안 한다).
    void SetState(usize index, WebImageItemState state, ErrorCode error = ErrorCode::None) noexcept;
    // 마지막 배치의 실제 표시 범위다. 숨겨진 탭과 분리된 행은 우선 대상에서 제외한다.
    void UpdateVisibleRange() noexcept;
    bool IsVisible(usize index) const noexcept;

    // WebImagesPage가 직접 읽고 쓰는 칸 상태다(이 견본 안에서만 쓴다).
    GalleryContext& context;
    Span<const WebImageSample> catalog;
    Array<WebImageItem> items;
    // 격자의 TileView다(MakeWebImageGrid가 기록).
    WeakPtr<TileView> viewport;
    // [visibleFirst, visibleEnd)가 보이는 칸이다(UpdateVisibleRange).
    usize visibleFirst = 0;
    usize visibleEnd = 0;

private:
    Result<void> BuildCard(usize index) noexcept;
};

} // namespace rocks::ui::gallery
