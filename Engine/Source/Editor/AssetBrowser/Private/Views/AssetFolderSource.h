#pragma once

#include "../Model/AssetBrowserModel.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// Asset Browser 폴더 트리의 행 원본이다(Docs/Design/RocksStrata 22.5절): 뿌리는 마운트, 자식은
// 비교 키 순 폴더다. 키는 폴더의 viewKey(비교 키 해시)다. model은 이 원본보다 오래 산다(패널이 함께
// 쥔다).
class AssetFolderSource final : public ui::TableRowSource {
public:
    AssetFolderSource(const AssetBrowserModel& model, SharedPtr<ui::TextShaper> shaper) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    const AssetBrowserModel& model_;
    SharedPtr<ui::TextShaper> shaper_;
};

} // namespace rocks::editor
