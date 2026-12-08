#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AssetBrowserView;

// 폴더 트리의 행 원본이다(Docs/Design/RocksStrata 22.5절 ST8a4 1·8 — 견본 BrowserFolderSource):
// 뿌리는 가상 폴더 All 하나(AssetBrowserAllViewKey), 그 아래 보이는 마운트 뿌리, 자식은 키 순
// 폴더다. 키는 폴더 viewKey다(다시 만들어도 같은 폴더는 같은 키 — 펼침·선택이 따라간다).
class AssetBrowserFolderSource final : public ui::TableRowSource {
public:
    explicit AssetBrowserFolderSource(AssetBrowserView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    AssetBrowserView& view_;
};

} // namespace rocks::editor
