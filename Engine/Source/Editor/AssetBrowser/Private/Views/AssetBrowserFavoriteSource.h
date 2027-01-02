#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AssetBrowserView;

// Favorites 영역의 행 원본이다(Docs/Design/RocksStrata 22.5.2절 — UE SFavoritePathView): 즐겨 찾는
// 폴더를 더한 차례로 늘어놓고 자식은 없다. 키와 행은 폴더 트리와 같다.
class AssetBrowserFavoriteSource final : public ui::TableRowSource {
public:
    explicit AssetBrowserFavoriteSource(AssetBrowserView& view) noexcept : view_(view) {
    }

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    AssetBrowserView& view_;
};

} // namespace rocks::editor
