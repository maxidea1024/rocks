#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class SaveContentList;

// Save Content 목록의 행 원본이다. 키는 SaveContentList::KeyOf(행 번호)이고 차례는 목록의 정렬이다.
// 목록이 원본보다 오래 산다.
class SaveContentListSource final : public ui::TableRowSource {
public:
    explicit SaveContentListSource(SaveContentList& list) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    SaveContentList& list_;
};

} // namespace rocks::editor
