#pragma once

#include "../Model/AssetBrowserQuery.h"

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AssetBrowserRowHost;

// 자산 보기의 행 원본이다(Docs/Design/RocksStrata 22.5절 ST8a4 1 — 견본 BrowserAssetSource, 행
// 재사용). 항목은 본체가 모은 지금 목록(AssetBrowserView::Shown — 목록 부품 키)이고, 행은 보기
// 방식(타일·목록)의 AssetBrowserAssetRow다.
class AssetBrowserAssetSource final : public ui::TableRowSource {
public:
    AssetBrowserAssetSource(AssetBrowserRowHost& view, AssetBrowserViewMode mode) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;
    // 보이지 않게 된 항목의 썸네일 요청을 놓는다.
    void ReleaseRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    AssetBrowserRowHost& view_;
    AssetBrowserViewMode mode_;
};

} // namespace rocks::editor
