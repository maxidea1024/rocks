#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class ClassPickerList;

// 클래스 고르기 목록의 줄 소스다(Docs/Design/RocksStrata 56.4절). 키는 ClassPickerList::KeyAt이다.
// UI 스레드 전용이다.
class ClassPickerRowSource final : public ui::TableRowSource {
public:
    // list가 더 오래 산다.
    explicit ClassPickerRowSource(ClassPickerList& list) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    ClassPickerList& list_;
};

} // namespace rocks::editor
