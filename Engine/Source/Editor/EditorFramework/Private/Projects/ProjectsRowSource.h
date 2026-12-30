#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class ProjectsView;

// Projects 패널 최근 목록의 행 원본이다(Docs/Design/RocksStrata 30.4절 8 ST7c3). 키는 항목 자리 + 1
// 이다(목록이 바뀌면 본체가 Refresh로 전부 다시 묶는다). 행은 ProjectsRow다.
class ProjectsRowSource final : public ui::TableRowSource {
public:
    explicit ProjectsRowSource(ProjectsView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    ProjectsView& view_;
};

} // namespace rocks::editor
