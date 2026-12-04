#pragma once
#include <UiWidget/Lists/ListViewWidget.h>

namespace rocks::ui {

// 행 key는 위 32 bit가 객체 slot, 아래 32 bit가 generation이다(목록 선택 key ↔ 항목 객체).
inline constexpr uint32 ObjectListRowKeySlotShift = 32;

inline uint64 ObjectListRowKey(ObjectHandle item) noexcept {
    return (static_cast<uint64>(item.slot) << ObjectListRowKeySlotShift) | item.generation;
}

// 레지스트리 안에서 슬롯·세대 조합이 행의 고유 키다. 삽입·삭제로 인덱스가 바뀌어도 선택을 보존한다.
class ObjectListRowSource final : public TableRowSource {
public:
    ObjectListRowSource(ObjectRegistry& objects, ObjectHandle owner,
                        ListViewWidget::CreateEntry&& create,
                        ListViewWidget::BindEntry&& bind) noexcept;
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;

private:
    ObjectRegistry& objects_;
    ObjectHandle owner_;
    ListViewWidget::CreateEntry create_;
    ListViewWidget::BindEntry bind_;
};
} // namespace rocks::ui
