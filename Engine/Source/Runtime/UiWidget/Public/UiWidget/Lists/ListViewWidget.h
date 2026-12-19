#pragma once

#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Lists/ListViewBaseWidget.h>
#include <UiWidget/Lists/WidgetListRowHeightMode.h>
#include <Core/Containers/HashMap.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

namespace rocks::ui {

class WidgetEntryRowSource;
class WidgetTemplate;

// 보이는 행만 생성한다. TakeElement 전에 SetSource로 모델을 연결한다(입력은 붙은 트리의
// Application).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ListViewWidget : public ListViewBaseWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit ListViewWidget(Allocator& allocator) noexcept;
    using CreateEntry = Delegate<Result<SharedPtr<Element>>(Allocator&)>;
    using BindEntry = Delegate<Result<void>(Element&, ObjectHandle)>;
    // 목록이 항목 객체에 대한 강한 GC 참조를 갖는다. 화면 밖 행의 Element는 회수해 재사용한다.
    // create는 빈 행을 만들고 bind는 현재 객체에 맞춰 내용을 모두 덮어쓴다.
    Result<void> UseObjectItems(ObjectRegistry& objects, CreateEntry&& create,
                                BindEntry&& bind) noexcept;
    // 항목 하나를 끝에 더하거나(AddItem) index에 넣거나(InsertItem) 뺀다(RemoveItem — UE
    // UListView::AddItem·RemoveItem). 남는 항목의 엔트리는 그대로다(RefreshItems). 빈 handle은
    // InvalidArgument, 이미 있는 항목은 AlreadyExists, 없는 항목 빼기는 NotFound다.
    Result<void> AddItem(ObjectRegistry& objects, ObjectHandle item) noexcept;
    Result<void> InsertItem(ObjectRegistry& objects, usize index, ObjectHandle item) noexcept;
    Result<void> RemoveItem(ObjectRegistry& objects, ObjectHandle item) noexcept;
    // 항목을 모두 빼고 선택을 지운다(UE ClearListItems — 행을 모두 반납한다).
    Result<void> ClearItems(ObjectRegistry& objects) noexcept;
    // 항목 배열을 통째로 바꾼다(UE UListView::SetListItems). 남는 항목의 엔트리는 그대로 두고
    // (순서가 바뀌면 행 자리만 옮긴다 — RefreshItems) 빠진 항목의 엔트리만 반납한다. 빠진
    // 항목의 선택은 다음 배치에서 지우고 선택 변경을 한 번 알린다. 빈 handle·중복은
    // InvalidArgument이고 항목은 그대로다(UE는 null을 조용히 버린다 — 53.7.2절 1항). 대상 검증
    // 실패(StaleHandle·TypeMismatch — ObjectRegistry::AssignReferences)도 그대로다. 트리는 뿌리
    // 항목을 바꾼다.
    //
    // 사용 예:
    //   const ObjectHandle next[] = {sword, shield};
    //   inventory.SetListItems(objects, next);
    Result<void> SetListItems(ObjectRegistry& objects, Span<const ObjectHandle> items) noexcept;
    Span<const ObjectHandle> Items() const noexcept;
    // item의 번호다(항목 → 번호 색인 — 상수 시간, 없거나 빈 handle이면 빈 값).
    Optional<uint32> FindItem(ObjectHandle item) const noexcept;
    // item 하나만 고른다(UE SetSelectedItem — 선택 방식과 무관하게 바꾼다, 트리는 보이는 자식
    // 항목도 된다). 빈 handle은 InvalidArgument, 떼어 낸 목록은 NotReady(뿌리에 없으면
    // NotFound), 보이는 모델에 없는 항목은 NotFound다.
    Result<void> SetSelectedItem(ObjectHandle item) noexcept;
    // item을 고르거나 푼다(UE SetItemSelection — 트리는 보이는 자식 항목도 된다, 53.7.2절 5항).
    // 빈 handle은 InvalidArgument, 보이는 모델에 없는 항목 고르기는 NotFound다.
    using ListViewBaseWidget::SetItemSelection;
    Result<void> SetItemSelection(ObjectHandle item, bool selected) noexcept;
    // 고른 항목 객체다(UE UListView::GetSelectedItem — 여럿이면 첫째, 없으면 빈 handle).
    ObjectHandle SelectedItem() const noexcept;
    Result<void> ScrollObjectIntoView(ObjectHandle item) noexcept;
    // 줄 높이다. Measured에서는 줄의 최소 높이다. 유한한 양수가 아니면 InvalidArgument다.
    Result<void> SetRowHeight(float height) noexcept;
    // 줄 높이 방식이다(기본 Fixed). Measured는 보이는 줄의 내용 높이를 잰다(UE UListView의 항목
    // 높이 — ListView::SetRowHeightMode와 같다). 화면에 있으면 바로 다시 배치한다. 여러 열
    // 보기(TileViewWidget)는 Measured를 받지 않는다(InvalidArgument — 값 불변).
    //
    // 사용 예:
    //   (void)list->SetRowHeightMode(ListRowHeightMode::Measured);
    //   (void)list->SetRowHeight(26);   // 최소 높이
    Result<void> SetRowHeightMode(ListRowHeightMode mode) noexcept;
    ListRowHeightMode RowHeightMode() const noexcept;

    // 엔트리 Widget 클래스다(UE UListViewBase::EntryWidgetClass — Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.1절). 주면 목록이 보이는 항목마다 이 클래스의
    // UserWidget 엔트리를 행으로 쓴다(스크롤하면 다른 항목에 다시 쓴다). 엔트리가
    // IUserListEntry를 구현했으면 선택·펼침·반납을, IUserObjectListEntry까지 구현했으면 항목도
    // 알린다. 빈 ClassRef는 엔트리 클래스를 끈다. 화면에 붙은 뒤에는 Busy, UseObjectItems를 이미
    // 불렀거나 엔트리 template·엔트리 에셋이 있으면 InvalidArgument다.
    //
    // 사용 예:
    //   (void)list->SetEntryWidgetClass(
    //       ClassRef<UserWidget>(GeneratedType<InventoryEntryWidget>::Id()));
    //   (void)list->AddItem(objects, item);
    Result<void> SetEntryWidgetClass(ClassRef<UserWidget> type) noexcept;
    ClassRef<UserWidget> EntryWidgetClass() const noexcept;
    // 에셋에서 Compile한 엔트리 template이다(엔트리 클래스 대신 — 53.7.3절). 클래스와 함께 주면
    // InvalidArgument, 붙은 뒤에는 Busy다. null은 template을 끈다. 에셋 트리의 목록은
    // WidgetTemplate::Instantiate가 엔트리 에셋의 template을 여기로 준다.
    Result<void> SetEntryTemplate(SharedPtr<const WidgetTemplate> entry) noexcept;
    // 엔트리 위젯 에셋이다(UE 위젯 블루프린트 엔트리 클래스 — 53.7.3절 1항). 에셋 트리에 두면
    // WidgetTemplateLibrary가 그 에셋을 Compile해 인스턴스의 목록에 엔트리 template으로 싣는다.
    // 코드로 만든 목록에는 실리지 않는다(SetEntryTemplate을 쓴다 — 에셋만 있고 template이 없으면
    // 붙을 때 Warning이다). 빈 ID는 끈다. 붙은 뒤 Busy, 엔트리 클래스가 있으면 InvalidArgument,
    // 할당 실패 OutOfMemory다.
    //
    // 사용 예(에디터 트리):
    //   (void)list->SetEntryWidgetAsset(inventoryEntryAsset);
    Result<void> SetEntryWidgetAsset(AssetId asset) noexcept;
    AssetId EntryWidgetAsset() const noexcept;
    // 엔트리 에셋 참조 그대로다(Compile이 대표 객체 경로까지 본다).
    const SoftObjectRef<WidgetAsset>& EntryWidgetAssetRef() const noexcept;
    // 엔트리 ViewModel 이름이다(UE EntryViewModelName — 53.7.3절 4항). 비어 있지 않으면 항목을
    // 엔트리에 기록할 때 항목 통지(OnListItemObjectSet) 뒤, 생성 사건 앞에 엔트리의 그 ViewModel
    // 슬롯에 항목 객체를 넣고(UserWidget::SetViewModel), 반납 때 비운다. 항목이 정의 클래스가
    // 아니거나(TypeMismatch) 정의가 없으면(NotFound) 목록마다 한 번 Error이고 슬롯은 빈다. 에셋
    // 트리의 목록은 WidgetTemplateLibrary가 엔트리 에셋의 Manual 정의인지 검사한다(RUI1021). 빈
    // 이름은 끈다. 붙은 뒤 Busy, 할당 실패 OutOfMemory다.
    //
    // 사용 예:
    //   (void)list->SetEntryViewModel("Item");
    Result<void> SetEntryViewModel(StringView name) noexcept;
    // 엔트리 ViewModel 이름이다(없으면 빈 문자열 — 목록이 살아 있는 동안 유효).
    StringView EntryViewModel() const noexcept;
    // 엔트리가 항목을 받아 붙었다·떨어졌다(UE OnEntryWidgetGenerated·OnEntryWidgetReleased —
    // 인자는 엔트리 Widget — UE UUserWidget&). 붙을 때마다 생성, 떨어질 때마다 해제가 짝이다.
    // 생성은 항목 통지 (OnListItemObjectSet) 뒤, 선택 통지 앞이다.
    Event<WeakObjectRef<UserWidget>>& OnEntryWidgetGenerated() noexcept;
    Event<WeakObjectRef<UserWidget>>& OnEntryWidgetReleased() noexcept;
    // item을 보이는 엔트리다(화면 밖·엔트리 클래스 없음이면 빈 handle — UE GetEntryWidgetFromItem).
    ObjectHandle EntryWidgetFromItem(ObjectHandle item) const noexcept;
    // 붙은 entry가 보이는 항목이다(없으면 빈 handle — UE GetListObjectFromEntry).
    ObjectHandle ItemFromEntryWidget(ObjectHandle entry) const noexcept;
    // 붙은 엔트리를 행 순서로 out 끝에 붙인다(UE GetDisplayedEntryWidgets). 실패하면 out은
    // 그대로다(OutOfMemory).
    Result<void> DisplayedEntryWidgets(Array<ObjectHandle>& out) const noexcept;
    // item이 선택돼 있는지다(UE IsItemSelected — 떼어 낸 목록은 거짓).
    bool IsItemSelected(ObjectHandle item) const noexcept;
    // 항목을 고를 수 있는지 묻는다(UE OnIsItemSelectableOrNavigable — 53.7.1절 8항). 거짓인
    // 항목은 navigation이 건너뛰고 클릭·범위·전체 선택이 고르지 않는다. 빈 delegate는 모두 참이다.
    void SetIsItemSelectable(Delegate<bool(ObjectHandle)>&& selectable) noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;
    // 잰 줄 높이를 받는 보기인지다(기본 참 — 여러 열 보기는 거짓).
    virtual bool SupportsMeasuredRows() const noexcept;
    Result<SharedPtr<Element>>
    CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept override;

private:
    friend class ObjectListRowSource;
    friend class WidgetEntryRowSource;

    // 엔트리 클래스나 template을 쓰는지다.
    bool UsesEntryWidgets() const noexcept;
    bool HasForeignSource() const noexcept;
    // 항목 → 번호 색인을 맞춘다(무효면 항목 배열에서 다시 만든다 — 53.7.2절 6항). 할당이
    // 실패하면 Warning과 거짓이다(찾기는 훑기로 한다).
    bool EnsureItemIndex() const noexcept;
    // 트리 보기가 parent 항목의 자식 키를 준다(기본은 자식 없음 — TreeViewWidget이 재정의한다,
    // 53.7.1절 12항). 돌려준 구간은 다음 호출까지만 쓴다.
    virtual Span<const uint64> ItemChildKeys(ObjectRegistry& objects, uint64 parent) noexcept;
    // 트리가 계층을 다시 만들기 시작한다(자식 키를 다시 묻는다)·끝냈다(성공하면 보이는 자식만
    // 쥔다 — 앞 계층의 자식은 행이 다시 붙을 때까지 한 번 더 쥔다).
    virtual void BeginItemChildren() noexcept;
    virtual void EndItemChildren(ObjectRegistry& objects, bool succeeded) noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "items") ObjectRefArray<Object> items_;
    ROCKS_PROPERTY(ReadOnly, Name = "entryWidgetClass", Edit, Category = "List Entries",
                   DisplayName = "Entry Widget Class")
    ClassRef<UserWidget> entryWidgetClass_;
    ROCKS_PROPERTY(ReadOnly, Name = "entryWidgetAsset", Edit, Category = "List Entries",
                   DisplayName = "Entry Widget Asset",
                   Help = "Widget asset used for each entry; its controller is the entry class.")
    SoftObjectRef<WidgetAsset> entryWidgetAsset_;
    ROCKS_PROPERTY(ReadOnly, Name = "entryViewModel", Edit, Category = "List Entries",
                   DisplayName = "Entry ViewModel",
                   Help = "Name of the entry's Manual ViewModel that receives each list item.")
    String entryViewModel_;
    // 엔트리 객체를 쥔다(GC root가 아니다 — 엔트리 → 항목 → 화면 순환도 거둔다, 53.7.1절 4항).
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "entryWidgets")
    ObjectRefArray<UserWidget> entryWidgets_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "entryWidgetGenerated", Params = "entry")
    Event<WeakObjectRef<UserWidget>> entryGenerated_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "entryWidgetReleased", Params = "entry")
    Event<WeakObjectRef<UserWidget>> entryReleased_;
    ROCKS_NATIVE() SharedPtr<const WidgetTemplate> entryTemplate_;
    ROCKS_NATIVE() SharedPtr<WidgetEntryRowSource> entrySource_;
    ROCKS_NATIVE() Delegate<bool(ObjectHandle)> isItemSelectable_;
    // 항목 → 번호 색인이다(항목 배열을 바꾸는 쪽이 무효로 하고 찾기가 다시 만든다).
    ROCKS_NATIVE() mutable HashMap<ObjectHandle, uint32> itemIndex_;
    ROCKS_NATIVE() mutable bool itemIndexValid_ = false;
    // "엔트리 template 없음" 경고를 이 목록에서 이미 냈는지다(한 번만 낸다).
    ROCKS_NATIVE() bool missingTemplateWarned_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "rowHeight", Edit, Category = "List Entries",
                   DisplayName = "Entry Height", Min = 0, ExclusiveMin)
    float rowHeight_ = 24;
    ROCKS_PROPERTY(ReadOnly, Name = "rowHeightMode", Edit, Category = "List Entries",
                   DisplayName = "Entry Height Mode",
                   Help =
                       "Fixed gives every entry the entry height; Measured uses the height of the "
                       "entry content and treats the entry height as the minimum.")
    WidgetListRowHeightMode rowHeightMode_ = WidgetListRowHeightMode::Fixed;
};

} // namespace rocks::ui
