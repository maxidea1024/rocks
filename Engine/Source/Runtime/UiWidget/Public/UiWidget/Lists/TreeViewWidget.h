#pragma once

#include <UiWidget/Lists/ListViewWidget.h>

namespace rocks::ui {

// 모델의 키로 노드를 펼치고 닫는다. 표시 중인 행만 생성하고 접은 하위 노드의 행은 반납한다.
// 객체 항목 트리(UE UTreeView)는 SetOnGetItemChildren으로 자식을 준다 — 트리가 계층을 다시 만들
// 때마다 보이는 항목만 묻는다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.1절 12항). 에셋 트리는 delegate 대신 childrenField(항목 클래스의 객체 배열 필드)를
// 쓴다(53.7.4절 6항 e).
//
// 사용 예(폴더 항목의 자식 파일):
//   tree->SetOnGetItemChildren(TreeViewWidget::GetItemChildren::CreateLambda(
//       [](ObjectRegistry& objects, ObjectHandle item, Array<ObjectHandle>& children) noexcept {
//           return AppendFolderFiles(objects, item, children);
//       }));
//   (void)tree->SetItemExpansion(folder, true);
ROCKS_CLASS()
class ROCKS_UIWIDGET_API TreeViewWidget final : public ListViewWidget {
    ROCKS_GENERATED_BODY()
public:
    // item의 자식 handle을 children 끝에 붙인다(UE FOnGetItemChildren). 실패하면 그 항목은 자식이
    // 없다(Warning). 자식만 붙이고 목록은 바꾸지 않는다(트리 배치 중에 부른다).
    using GetItemChildren =
        Delegate<Result<void>(ObjectRegistry&, ObjectHandle item, Array<ObjectHandle>& children)>;

    explicit TreeViewWidget(Allocator& allocator) noexcept;
    Result<void> SetExpanded(uint64 key, bool expanded) noexcept;
    Result<void> ExpandAll() noexcept;
    void CollapseAll() noexcept;
    bool IsExpanded(uint64 key) const noexcept;
    // 객체 항목의 자식을 주는 delegate다(UE SetOnGetItemChildren). 바꾸면 목록을 다시 채운다. 빈
    // delegate는 자식 없음이다.
    void SetOnGetItemChildren(GetItemChildren&& children) noexcept;
    // item이 펼쳐져 있는지다(UE IsItemExpanded — 떼어 낸 트리는 거짓).
    bool IsItemExpanded(ObjectHandle item) const noexcept;
    // item을 펼치거나 접는다(UE SetItemExpansion). 빈 handle은 InvalidArgument, 붙기 전이면
    // NotReady다.
    Result<void> SetItemExpansion(ObjectHandle item, bool expanded) noexcept;
    // 항목 클래스의 객체 배열 필드로 자식을 준다(53.7.4절 6항 e — 에셋 트리용 Rocks 추가, UE는
    // delegate만 있다). field는 항목 클래스의 ObjectRefArray<T> 필드 stable ID이고, 빈 Guid는
    // 끈다. delegate가 없을 때만 쓴다(둘 다 있으면 delegate가 이기고 트리마다 한 번 Warning).
    // 항목에 그 필드가 없거나 객체 배열이 아니면 그 항목은 자식이 없다(트리마다 한 번 Warning).
    // 자식 배열의 통지는 따르지 않는다 — 펼침·RefreshItems·SetListItems 때 다시 묻는다. 바꾸면
    // 목록을 다시 채운다.
    //
    // 사용 예(폴더 항목의 children 필드):
    //   tree->SetChildrenField(folderChildrenFieldId);   // Folder 스키마의 children 필드 id
    //   (void)tree->SetItemExpansion(root, true);
    void SetChildrenField(Guid field) noexcept;
    Guid ChildrenField() const noexcept;

protected:
    Result<SharedPtr<Element>>
    CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept override;

private:
    // 부모 키의 자식 키 구간이다(childKeys_ 안).
    struct ChildRange {
        uint32 start = 0;
        uint32 count = 0;
    };

    Span<const uint64> ItemChildKeys(ObjectRegistry& objects, uint64 parent) noexcept override;
    void BeginItemChildren() noexcept override;
    void EndItemChildren(ObjectRegistry& objects, bool succeeded) noexcept override;
    // 이 트리의 첫 자식 묻기 문제면 참이다(Warning은 자식 소스 — delegate·childrenField — 를 바꿀
    // 때마다 한 번).
    bool TakeChildrenWarning() noexcept;
    // 항목의 자식을 delegate 또는 childrenField로 children에 읽는다.
    Result<void> QueryItemChildren(ObjectRegistry& objects, ObjectHandle item,
                                   Array<ObjectHandle>& children) noexcept;

    // 보이는 항목의 자식을 쥔다(자식만 쥔 쪽이 없어도 보이는 동안 거두지 않는다). 지금 계층과
    // 앞 계층(아직 붙은 행의 항목)의 자식이다 — 계층 다시 만들기가 성공할 때 줄인다.
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "treeChildren")
    ObjectRefArray<Object> treeChildren_;
    ROCKS_NATIVE() GetItemChildren getChildren_;
    ROCKS_NATIVE() HashMap<uint64, ChildRange> childRanges_;
    ROCKS_NATIVE() Array<uint64> childKeys_;
    // childKeys_와 짝인 지금 계층의 자식 handle과, 앞 계층(마지막으로 성공한 계층)의 자식이다.
    ROCKS_NATIVE() Array<ObjectHandle> childHandles_;
    ROCKS_NATIVE() Array<ObjectHandle> shownHandles_;
    ROCKS_NATIVE() bool childrenWarned_ = false;
    // delegate와 childrenField가 둘 다 있다는 Warning을 이미 냈는지다.
    ROCKS_NATIVE() bool childrenSourceWarned_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "childrenField", Edit, Category = "List Entries",
                   DisplayName = "Children Field",
                   Help = "Object array field of the item class that gives the children of each "
                          "item.")
    Guid childrenField_{};
};

} // namespace rocks::ui
