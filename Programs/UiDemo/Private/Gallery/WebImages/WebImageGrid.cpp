#include "WebImageGrid.h"

#include "WebImageRows.h"

#include <UiFramework/Lists/TileView.h>

namespace rocks::ui::gallery {

namespace {

// 칸 크기(카드 + 바깥 여백)와 격자가 요구하는 최소 크기다.
constexpr float WebImageTileWidth = 176;
constexpr float WebImageTileHeight = 174;
constexpr Vec2 WebImageGridDesiredSize{320, 240};

// TileView는 화면에 보이는 타일만 배치하고 입력·휠 스크롤·스크롤 막대(목록 막대 — 38장)를
// 처리한다. 이 칸은 격자 최소 크기만 정한다.
class WebImageGrid final : public Element {
    ROCKS_UI_ELEMENT(WebImageGrid, Element)

public:
    explicit WebImageGrid(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> Initialize(Allocator& allocator, const SharedPtr<WebImageRows>& rows) noexcept {
        auto tiles = SharedPtr<TileView>::TryMake(allocator, allocator, rows.ToSharedRef());
        if (!tiles) {
            return Result<void>::Failure(tiles.Error());
        }

        tiles_ = tiles.Value();
        rows->viewport = WeakPtr<TileView>(tiles_);
        // 그림 타일은 바탕이 없다.
        tiles_->SetRowStyle(DefaultSimpleTableRowStyle());
        tiles_->SetSelectionMode(ListSelectionMode::None);
        auto built = tiles_->SetTileWidth(WebImageTileWidth);
        if (built) {
            built = tiles_->SetRowHeight(WebImageTileHeight);
        }

        if (built) {
            built = TryAddChild(tiles_);
        }

        return built;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return WebImageGridDesiredSize;
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        return tiles_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
    }

private:
    SharedPtr<TileView> tiles_;
};

} // namespace

Result<SharedPtr<Element>> MakeWebImageGrid(GalleryContext& context,
                                            const SharedPtr<WebImageRows>& rows) noexcept {
    auto made = SharedPtr<WebImageGrid>::TryMake(context.allocator, context.allocator);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto built = made.Value()->Initialize(context.allocator, rows);
    return built ? Result<SharedPtr<Element>>::Success(made.Value())
                 : Result<SharedPtr<Element>>::Failure(built.Error());
}

} // namespace rocks::ui::gallery
