#pragma once

#include "WebImagesPage.h"

#include <UiFramework/Lists/TableRowSource.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui {

class TileView;
}

namespace rocks::ui::gallery {

enum class WebImageItemState : uint8 {
    Queued,
    Loading,
    Ready,
    Failed
};

struct WebImageItem {
    // 갱신 중에는 새 요청을 중단해도 이미 표시한 이미지는 보존한다.
    SharedPtr<RemoteImageView> image;
    SharedPtr<RemoteImageView> request;
    SharedPtr<RemoteImageView> placeholder;
    SharedPtr<Element> card;
    SharedPtr<Frame> pictureFrame;
    SharedPtr<TextLabel> statusLabel;
    WebImageItemState state = WebImageItemState::Queued;
    ErrorCode error = ErrorCode::None;
};

class WebImageRows final : public TableRowSource {
public:
    WebImageRows(GalleryContext& context, Span<const WebImageSample> catalog) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    void ReleaseRow(Element& row, TableItem item) noexcept override;

    Result<void> Show(usize index, const SharedPtr<RemoteImageView>& image) noexcept;
    void SetState(usize index, WebImageItemState state, ErrorCode error = ErrorCode::None) noexcept;
    // 마지막 배치의 실제 표시 범위다. 숨겨진 탭과 분리된 행은 우선 대상에서 제외한다.
    void UpdateVisibleRange() noexcept;
    bool IsVisible(usize index) const noexcept;

    GalleryContext& context;
    Span<const WebImageSample> catalog;
    Array<WebImageItem> items;
    WeakPtr<TileView> viewport;
    usize visibleFirst = 0;
    usize visibleEnd = 0;

private:
    Result<void> BuildCard(usize index) noexcept;
};

Result<SharedPtr<Element>> MakeWebImageGrid(GalleryContext& context,
                                            const SharedPtr<WebImageRows>& rows) noexcept;

} // namespace rocks::ui::gallery
