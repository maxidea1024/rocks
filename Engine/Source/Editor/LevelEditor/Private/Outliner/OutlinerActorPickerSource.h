#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class OutlinerActorPicker;

// Attach To 선택기 목록의 행 원본이다(36장 36.3절 19): 뿌리는 선택기 후보 차례이고(키는 차례 + 1 —
// 0은 빈 키다) 행은 OutlinerActorPickerRow다. 후보가 바뀌면 선택기가 목록을 다시 채운다.
class OutlinerActorPickerSource final : public ui::TableRowSource {
public:
    explicit OutlinerActorPickerSource(OutlinerActorPicker& picker) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    OutlinerActorPicker& picker_;
};

} // namespace rocks::editor
