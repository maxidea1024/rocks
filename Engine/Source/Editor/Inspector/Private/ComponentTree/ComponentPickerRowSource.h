#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class ComponentPicker;

// 컴포넌트 더하기 목록의 행 원본이다(Docs/Design/RocksStrata 47.6.1절 7): 키는 보이는 줄 차례 +
// 1이고 묶음 제목 줄은 고를 수 없다. UI 스레드 전용이다.
class ComponentPickerRowSource final : public ui::TableRowSource {
public:
    explicit ComponentPickerRowSource(ComponentPicker& picker) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    bool IsItemSelectable(ui::TableItem item) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    ComponentPicker& picker_;
};

} // namespace rocks::editor
