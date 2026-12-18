#pragma once
#include <UiWidget/Lists/ListViewWidget.h>

namespace rocks::ui {

// 행 key는 위 32 bit가 객체 slot, 아래 32 bit가 generation이다(목록 선택 key ↔ 항목 객체).
inline constexpr uint32 ObjectListRowKeySlotShift = 32;

inline uint64 ObjectListRowKey(ObjectHandle item) noexcept {
    return (static_cast<uint64>(item.slot) << ObjectListRowKeySlotShift) | item.generation;
}

// key의 항목 handle이다(registry는 목록이 붙은 저장소).
inline ObjectHandle ObjectListRowItem(uint32 registry, uint64 key) noexcept {
    return {registry, static_cast<uint32>(key >> ObjectListRowKeySlotShift),
            static_cast<uint32>(key)};
}

// 레지스트리 안에서 슬롯·세대 조합이 행의 고유 키다. 삽입·삭제로 인덱스가 바뀌어도 선택을 보존한다.
// 행 생성·묶음은 UseObjectItems의 Element delegate이고, 엔트리 Widget 원본(WidgetEntryRowSource)은
// 이를 재정의한다. 항목을 고를 수 있는지는 목록 Widget의 SetIsItemSelectable delegate가 정한다.
class ObjectListRowSource : public TableRowSource {
public:
    ObjectListRowSource(ObjectRegistry& objects, ObjectHandle owner,
                        ListViewWidget::CreateEntry&& create,
                        ListViewWidget::BindEntry&& bind) noexcept;
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    bool IsItemSelectable(TableItem item) const noexcept override;
    // 트리 자식은 목록 Widget에 묻는다(TreeViewWidget의 자식 delegate — 53.7.1절 12항).
    void BeginHierarchy() noexcept override;
    void EndHierarchy(bool succeeded) noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;

protected:
    ObjectHandle ItemOf(TableItem item) const noexcept;

    ObjectRegistry& objects_;
    ObjectHandle owner_;

private:
    ListViewWidget::CreateEntry create_;
    ListViewWidget::BindEntry bind_;
};
} // namespace rocks::ui
