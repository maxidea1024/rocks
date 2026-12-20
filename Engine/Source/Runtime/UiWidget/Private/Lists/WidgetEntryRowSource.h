#pragma once

#include "ObjectListRowSource.h"

namespace rocks::ui {

class WidgetTemplate;

// 엔트리 Widget(UserWidget)을 행으로 쓰는 객체 목록 원본이다
// (Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.1절). 행 재사용은
// ListView의 반납 보관 한 겹이고 엔트리와 행 Element는 1:1이다 — CreateRow가 엔트리를 만들고(목록
// Widget의 entryWidgets_가 쥔다), ReleaseRow는 통지만, DiscardRow가 엔트리를 놓는다. 엔트리가
// IUserListEntry·IUserObjectListEntry를 구현했으면 항목·선택·펼침·반납을 바뀔 때만 리플렉션 함수
// 호출로 알린다(Sparks 구현도 같은 경로). 통지 실패는 목록마다 한 번 Warning이다. UI 스레드
// 전용이다.
class WidgetEntryRowSource final : public ObjectListRowSource {
public:
    // entryClass(엔트리 클래스) 또는 entryTemplate(에셋 엔트리) 중 하나로 엔트리를 만든다.
    WidgetEntryRowSource(ObjectRegistry& objects, ObjectHandle owner, TypeId entryClass,
                         SharedPtr<const WidgetTemplate> entryTemplate) noexcept;
    // 비어 있지 않으면 항목을 엔트리의 이 이름 ViewModel 슬롯에 넣는다(53.7.3절 4항). 행을 만들기
    // 전에만 바꾼다(행이 있으면 Busy). 할당 실패는 OutOfMemory다(원본을 쓰지 않는다).
    Result<void> AssignEntryViewModel(StringView name) noexcept;

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(Element& row, TableItem item) noexcept override;
    Result<void> UpdateRow(Element& row, TableItem previous, TableItem item) noexcept override;
    void SetRowSelected(Element& row, TableItem item, bool selected) noexcept override;
    void ReleaseRow(Element& row, TableItem item) noexcept override;
    void DiscardRow(Element& row) noexcept override;
    bool IsRowSelectable(Element& row, TableItem item) noexcept override;

    // 붙은 행 Element의 엔트리·항목이다(없거나 떨어진 행이면 빈 handle).
    ObjectHandle EntryOfRow(const Element& row) const noexcept;
    ObjectHandle ItemOfRow(const Element& row) const noexcept;
    // item을 보이는 엔트리·entry가 보이는 항목이다(없으면 빈 handle).
    ObjectHandle EntryOfItem(ObjectHandle item) const noexcept;
    ObjectHandle ItemOfEntry(ObjectHandle entry) const noexcept;
    // 원본이 쥔 엔트리 수다(붙은 행 + 반납 보관 행).
    usize EntryCount() const noexcept;
    // 모든 행을 버린다(붙은 행은 반납 통지 뒤). 목록 Element가 ReleaseElements 없이 사라져 행이
    // 원본에 돌아오지 못했을 때 새 Element를 만들기 전에 쓴다(ListView 소멸자는 원본을 부르지
    // 않는다 — 53.7.1절 3항).
    void DiscardAllRows() noexcept;
    // 이 원본이 entryClass·entryTemplate·entryViewModel로 엔트리를 만드는지다(목록 설정이
    // 바뀌었는지 본다).
    bool Matches(TypeId entryClass, const WidgetTemplate* entryTemplate,
                 StringView entryViewModel) const noexcept;

private:
    struct Row {
        const Element* element = nullptr;
        ObjectHandle entry;
        ObjectHandle item;
        bool attached = false;
        bool selected = false;
        bool expanded = false;
        // 엔트리가 IUserListEntry(선택·펼침·반납)·IUserObjectListEntry(항목)를 구현했는지다(만들
        // 때 한 번 본다).
        bool notifies = false;
        bool takesItem = false;
    };

    Row* FindRow(const Element& row) noexcept;
    void DiscardAt(usize index) noexcept;
    const Row* FindRow(const Element& row) const noexcept;
    // 항목 기록·생성 사건이다(53.7.1절 5항 — 항목 → 생성 → 선택).
    void Attach(Row& row, ObjectHandle item, bool expanded) noexcept;
    void Detach(Row& row) noexcept;
    void NotifySelection(Row& row, bool selected) noexcept;
    void NotifyExpansion(Row& row, bool expanded) noexcept;
    void BroadcastEntryEvent(bool generated, ObjectHandle entry) noexcept;
    // 통지 실패를 목록마다 한 번 남긴다.
    void WarnOnce(StringView function, ErrorCode error) noexcept;
    // 엔트리 ViewModel 슬롯에 model을 넣는다(빈 handle은 비운다 — 53.7.3절 4항).
    void SetEntryViewModel(ObjectHandle entry, ObjectHandle model) noexcept;
    // 엔트리 ViewModel 넣기·비우기 실패를 목록마다 한 번 Error로 남긴다.
    void LogViewModelFailure(ErrorCode error) noexcept;

    TypeId entryClass_;
    SharedPtr<const WidgetTemplate> entryTemplate_;
    String entryViewModel_;
    Array<Row> rows_;
    // 다음 엔트리 이름 번호다(목록 outer 아래 이름이 겹치지 않게 — Entry0, Entry1, ...).
    uint32 nextEntry_ = 0;
    bool warned_ = false;
    bool viewModelErrorLogged_ = false;
};

} // namespace rocks::ui
