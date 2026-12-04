#include "WebImageGrid.h"

#include "WebImageRows.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui::gallery {

namespace {

// 칸 크기(카드 + 바깥 여백)와 격자가 요구하는 최소 크기다.
constexpr float WebImageTileWidth = 176;
constexpr float WebImageTileHeight = 174;
constexpr Vec2 WebImageGridDesiredSize{320, 240};

// TileView는 화면에 보이는 타일만 배치하고 입력·휠 스크롤을 처리한다.
class WebImageGrid final : public Element {
    ROCKS_UI_ELEMENT(WebImageGrid, Element)

public:
    explicit WebImageGrid(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> Initialize(Allocator& allocator, const SharedPtr<WebImageRows>& rows) noexcept {
        auto tiles = SharedPtr<TileView>::TryMake(allocator, allocator, rows.ToSharedRef());
        auto scroll = SharedPtr<ScrollBar>::TryMake(allocator, allocator);
        if (!tiles || !scroll) {
            return Result<void>::Failure(!tiles ? tiles.Error() : scroll.Error());
        }

        tiles_ = tiles.Value();
        rows->viewport = WeakPtr<TileView>(tiles_);
        bar_ = scroll.Value();
        tiles_->SetSelectionMode(ListSelectionMode::None);
        auto built = tiles_->SetTileWidth(WebImageTileWidth);
        if (built) {
            built = tiles_->SetRowHeight(WebImageTileHeight);
        }

        if (built) {
            built = TryAddChild(tiles_);
        }

        if (built) {
            built = TryAddChild(bar_);
        }

        bar_->SetOnScrolled(Delegate<void(float)>::CreateLambda(
            [target = WeakPtr<TileView>(tiles_)](float fraction) noexcept {
                if (auto view = target.Lock()) {
                    const double extent = view->GetGeometry().size.y + view->MaxScrollOffset();
                    if (auto scrolled = view->SetScrollOffset(fraction * extent); !scrolled) {
                        Log::Warning(LogUiDemo, "The web image grid could not scroll ({Error})",
                                     ErrorCodeName(scrolled.Error()));
                    }
                }
            }));
        return built;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return WebImageGridDesiredSize;
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        const float width = math::Min(geometry.size.x, bar_->GetDesiredSize().x);
        const float available = geometry.size.x - width;
        auto arranged =
            tiles_->ArrangeIfNeeded(geometry.MakeChild({available, geometry.size.y}, {}, {}, {}));
        if (!arranged) {
            return arranged;
        }

        const double extent = tiles_->MaxScrollOffset() + geometry.size.y;
        const float offset = extent > 0 ? static_cast<float>(tiles_->ScrollOffset() / extent) : 0;
        const float thumb = extent > 0 ? static_cast<float>(geometry.size.y / extent) : 1;
        bar_->SetVisibility(thumb < 1 ? Visibility::Visible : Visibility::Hidden);
        auto synced = bar_->SetState(offset, thumb);
        if (!synced) {
            return synced;
        }

        return bar_->ArrangeIfNeeded(
            geometry.MakeChild({width, geometry.size.y}, {1, 0, 0, 1, available, 0}, {}, {}));
    }

private:
    SharedPtr<TileView> tiles_;
    SharedPtr<ScrollBar> bar_;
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
