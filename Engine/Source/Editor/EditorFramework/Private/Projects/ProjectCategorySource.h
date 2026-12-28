#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class NewProjectView;

// 새 프로젝트 창 분류 목록의 행 원본이다(Docs/Design/RocksStrata 43.4.3절 2). 키는 자리 +
// 1이다(목록이 바뀌면 본체가 Refresh로 다시 묶는다). 행은 ProjectCategoryTile이다.
class ProjectCategorySource final : public ui::TableRowSource {
public:
    explicit ProjectCategorySource(NewProjectView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    NewProjectView& view_;
};

} // namespace rocks::editor
