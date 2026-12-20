#include "HomeTileSource.h"

#include "HomeTile.h"
#include "HomeTiles.h"

namespace rocks::editor {

HomeTileSource::HomeTileSource(HomeTiles& tiles) noexcept : tiles_(tiles) {
}

uint32 HomeTileSource::RootCount() const noexcept {
    return static_cast<uint32>(tiles_.Count());
}

uint64 HomeTileSource::RootKey(uint32 index) const noexcept {
    return HomeTiles::KeyOf(index);
}

Result<SharedPtr<ui::Element>> HomeTileSource::CreateRow(Allocator& allocator) noexcept {
    auto tile = SharedPtr<HomeTile>::TryMake(allocator, allocator, tiles_.Shaper());
    if (!tile) {
        return Result<SharedPtr<ui::Element>>::Failure(tile.Error());
    }

    auto ready = tile.Value()->Initialize();
    if (!ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    // 타일 툴팁이다(UE SProjectBrowser MakeProjectToolTip — 이름·설명·경로·엔진). 다시 쓰이는
    // 타일은 지금 묶인 키로 연다.
    HomeTile* self = tile.Value().Get();
    HomeTiles* tiles = &tiles_;
    auto tipped = tile.Value()->SetToolTipFactory(ui::Element::ToolTipFactory::CreateLambda(
        [self, tiles]() noexcept { return tiles->MakeToolTip(HomeTiles::IndexOf(self->Key())); }));
    return tipped ? Result<SharedPtr<ui::Element>>::Success(tile.Value())
                  : Result<SharedPtr<ui::Element>>::Failure(tipped.Error());
}

Result<void> HomeTileSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = HomeTiles::IndexOf(item.key);
    if (index >= tiles_.Count()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<HomeTile>(row).Bind(item, tiles_.TileContent(index));
}

void HomeTileSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<HomeTile>(row).SetSelected(selected);
}

} // namespace rocks::editor
