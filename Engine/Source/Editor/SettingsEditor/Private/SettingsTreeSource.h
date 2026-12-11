#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class SettingsView;

// 설정 범주 트리의 행 원본이다(Docs/Design/RocksStrata 31장 세부 13): 뿌리는 그 컨테이너의
// 범주(카탈로그 순서), 자식은 범주의 절이다. 키는 SettingsView가 정한다(범주는
// SettingsTreeCategoryBit | 범주 번호, 절은 카탈로그 번호 + 1).
class SettingsTreeSource final : public ui::TableRowSource {
public:
    explicit SettingsTreeSource(SettingsView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    SettingsView& view_;
};

} // namespace rocks::editor
