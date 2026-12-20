#include "../Core/MakeWidgetElement.h"
#include "../Core/ObjectArrayField.h"
#include "ObjectListRowSource.h"
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Lists/TreeViewWidget.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTreeViewWidget{"UiWidget.List"};

} // namespace

TreeViewWidget::TreeViewWidget(Allocator& allocator) noexcept
    : ListViewWidget(allocator), treeChildren_(allocator), childRanges_(allocator),
      childKeys_(allocator), childHandles_(allocator), shownHandles_(allocator) {
}

Result<SharedPtr<Element>>
TreeViewWidget::CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept {
    return MakeWidgetElement<TreeView>(allocator, source);
}

Result<void> TreeViewWidget::SetExpanded(uint64 key, bool expanded) noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<TreeView>(*live).SetExpanded(key, expanded)
                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> TreeViewWidget::ExpandAll() noexcept {
    auto live = CachedElement();
    return live ? StaticElementCast<TreeView>(*live).ExpandAll()
                : Result<void>::Failure(ErrorCode::NotReady);
}

void TreeViewWidget::CollapseAll() noexcept {
    if (auto live = CachedElement()) {
        StaticElementCast<TreeView>(*live).CollapseAll();
    }
}

bool TreeViewWidget::IsExpanded(uint64 key) const noexcept {
    auto live = CachedElement();
    return live && StaticElementCast<TreeView>(*live).IsExpanded(key);
}

void TreeViewWidget::SetOnGetItemChildren(GetItemChildren&& children) noexcept {
    getChildren_ = Move(children);
    childrenWarned_ = false;
    childrenSourceWarned_ = false;
    // 캐시는 다음 계층 다시 만들기(BeginHierarchy)가 비운다.
    Refresh();
}

void TreeViewWidget::SetChildrenField(Guid field) noexcept {
    childrenField_ = field;
    childrenWarned_ = false;
    childrenSourceWarned_ = false;
    Refresh();
}

Guid TreeViewWidget::ChildrenField() const noexcept {
    return childrenField_;
}

bool TreeViewWidget::IsItemExpanded(ObjectHandle item) const noexcept {
    return !item.IsNull() && IsExpanded(ObjectListRowKey(item));
}

Result<void> TreeViewWidget::SetItemExpansion(ObjectHandle item, bool expanded) noexcept {
    if (item.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return SetExpanded(ObjectListRowKey(item), expanded);
}

Span<const uint64> TreeViewWidget::ItemChildKeys(ObjectRegistry& objects, uint64 parent) noexcept {
    if (!getChildren_.IsBound() && childrenField_ == Guid{}) {
        return {};
    }

    if (const ChildRange* known = childRanges_.Find(parent)) {
        return Span<const uint64>(childKeys_.Data() + known->start, known->count);
    }

    // 처음 묻는 부모다: delegate(없으면 childrenField)에 묻고 자식을 캐시에 쥔다.
    const ObjectHandle item = ObjectListRowItem(Handle().registry, parent);
    Array<ObjectHandle> children(objects.ObjectAllocator());
    if (auto asked = QueryItemChildren(objects, item, children); !asked) {
        if (TakeChildrenWarning()) {
            Log::Warning(LogTreeViewWidget,
                         "A tree item children query failed ({Error}); the item has no children "
                         "(later problems of this tree are not logged)",
                         ErrorCodeName(asked.Error()));
        }

        children.Clear();
    }

    // 키·handle 자리를 먼저 잡아 둘이 어긋나지 않게 한다.
    const auto start = static_cast<uint32>(childKeys_.Size());
    if (auto keys = childKeys_.TryEnsureCapacity(childKeys_.Size() + children.Size()); !keys) {
        children.Clear();
    } else if (auto handles =
                   childHandles_.TryEnsureCapacity(childHandles_.Size() + children.Size());
               !handles) {
        children.Clear();
    }

    const auto access = objects.OwnerAccess();
    for (const ObjectHandle child : children) {
        if (child.IsNull()) {
            if (TakeChildrenWarning()) {
                Log::Warning(LogTreeViewWidget,
                             "A tree item children query returned an empty handle (later problems "
                             "of this tree are not logged)");
            }

            continue;
        }

        if (auto held = objects.AddReference(access, Handle(), treeChildren_, child); !held) {
            if (TakeChildrenWarning()) {
                Log::Warning(LogTreeViewWidget,
                             "A tree child could not be held ({Error}; later problems of this "
                             "tree are not logged)",
                             ErrorCodeName(held.Error()));
            }

            continue;
        }

        (void)childKeys_.TryPushBack(ObjectListRowKey(child)); // 자리는 위에서 잡았다.
        (void)childHandles_.TryPushBack(child);
    }

    const ChildRange range{start, static_cast<uint32>(childKeys_.Size()) - start};
    if (auto recorded = childRanges_.Insert(parent, range); !recorded) {
        // 기록하지 못한 구간은 버린다(같은 부모를 다시 물어도 키가 겹쳐 쌓이지 않게).
        Log::Warning(LogTreeViewWidget, "A tree children range could not be stored ({Error})",
                     ErrorCodeName(recorded.Error()));
        (void)childKeys_.TryRemoveAt(start, range.count);
        (void)childHandles_.TryRemoveAt(start, range.count);
        return {};
    }

    return Span<const uint64>(childKeys_.Data() + range.start, range.count);
}

void TreeViewWidget::BeginItemChildren() noexcept {
    // 키 테이블만 비운다 — 참조는 EndItemChildren이 성공한 계층에 맞춰 줄인다.
    childRanges_.Clear();
    childKeys_.Clear();
    childHandles_.Clear();
}

void TreeViewWidget::EndItemChildren(ObjectRegistry& objects, bool succeeded) noexcept {
    // 실패하면 트리가 앞 계층을 그대로 보이므로 쥔 참조를 그대로 둔다(다음 성공 때 줄인다).
    if (!succeeded) {
        return;
    }

    // 지금 계층과 앞 계층(다음 배치에서 행이 다시 붙기 전까지 붙은 행의 항목)의 자식만 남긴다.
    const auto access = objects.OwnerAccess();
    if (auto cleared = objects.ClearReferences(access, Handle(), treeChildren_); !cleared) {
        Log::Warning(LogTreeViewWidget, "The tree children cache could not be trimmed ({Error})",
                     ErrorCodeName(cleared.Error()));
        return;
    }

    const auto holdAll = [&](const Array<ObjectHandle>& generation) noexcept {
        for (const ObjectHandle child : generation) {
            if (auto held = objects.AddReference(access, Handle(), treeChildren_, child);
                !held && TakeChildrenWarning()) {
                Log::Warning(LogTreeViewWidget,
                             "A tree child could not be held again ({Error}; later problems of "
                             "this tree are not logged)",
                             ErrorCodeName(held.Error()));
            }
        }
    };
    holdAll(shownHandles_);
    holdAll(childHandles_);

    shownHandles_.Clear();
    if (auto reserved = shownHandles_.TryEnsureCapacity(childHandles_.Size()); !reserved) {
        Log::Warning(LogTreeViewWidget, "The shown tree children could not be recorded ({Error})",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    for (const ObjectHandle child : childHandles_) {
        (void)shownHandles_.TryPushBack(child); // 자리는 위에서 잡았다.
    }
}

Result<void> TreeViewWidget::QueryItemChildren(ObjectRegistry& objects, ObjectHandle item,
                                               Array<ObjectHandle>& children) noexcept {
    if (getChildren_.IsBound()) {
        // 코드 delegate가 이긴다 — 에셋의 childrenField는 쓰지 않는다(53.7.4절 6항 e).
        if (childrenField_ != Guid{} && !childrenSourceWarned_) {
            childrenSourceWarned_ = true;
            Log::Warning(LogTreeViewWidget,
                         "A tree has both a children delegate and a children field; the "
                         "delegate is used");
        }

        return getChildren_.Execute(objects, item, children);
    }

    return ReadObjectArrayField(objects, item, childrenField_, children);
}

bool TreeViewWidget::TakeChildrenWarning() noexcept {
    if (childrenWarned_) {
        return false;
    }

    childrenWarned_ = true;
    return true;
}

} // namespace rocks::ui
