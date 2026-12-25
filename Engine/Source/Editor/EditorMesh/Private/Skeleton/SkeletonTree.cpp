#include "SkeletonTree.h"

#include "../EditorMeshLog.h"
#include "SkeletonBlendHeader.h"
#include "SkeletonEditing.h"
#include "SkeletonModel.h"
#include "SkeletonSelection.h"
#include "SkeletonState.h"
#include "SkeletonTreeRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_tree_file {

namespace {

constexpr TextLiteral NameColumnText = Loc("SkeletonTree.Column.Name", "Name");
constexpr TextLiteral RetargetColumnText =
    Loc("SkeletonTree.Column.Retargeting", "Translation Retargeting");
// 채움 열의 폭 비율이다(UE CreateTreeColumns).
constexpr float NameColumnWeight = 0.5f;
constexpr float RetargetColumnWeight = 0.25f;

void WarnTree(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The skeleton tree could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_tree_file

using namespace skeleton_tree_file;

SkeletonTree::SkeletonTree(Allocator& allocator, Args&& args) noexcept
    : Element(allocator), allocator_(allocator), args_(Move(args)), filter_(allocator),
      keys_(allocator), collapsed_(allocator), searchText_(allocator),
      rename_(PendingRowRename::FindEditor::CreateLambda([this](uint32) noexcept {
          const SkeletonTreeRow* const row = FindRow(State().Model().Find(renaming_));
          return row != nullptr ? row->Editor() : nullptr;
      })),
      blendRename_(PendingRowRename::FindEditor::CreateLambda(
          [this](uint32) noexcept { return blendHeader_->Editor(); })) {
}

SkeletonTree::~SkeletonTree() noexcept {
    Disconnect();
    if (tree_) {
        tree_->SetOnSelectionChanged({});
        tree_->SetOnItemClicked({});
        tree_->SetOnExpansionChanged({});
        tree_->SetOnItemDoubleClicked({});
        tree_->SetOnRowDragDetected({});
    }

    if (header_) {
        header_->SetOnColumnsChanged({});
        (void)header_->SetColumnMenu(SkeletonBlendColumn, {});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

Result<void> SkeletonTree::Initialize() noexcept {
    if (tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args_.state || !args_.options || !args_.editing || !args_.commands || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto ready = BuildHeader();
    if (ready) {
        ready = tree.Value()->SetRowHeight(SkeletonTreeRowHeight);
    }

    if (ready) {
        ready = TryAddChild(tree.Value());
    }

    if (ready) {
        ready = BuildContextMenu();
    }

    if (!ready) {
        return ready;
    }

    if (auto heard =
            args_.state->OnModelChanged().TryAddRaw(this, &SkeletonTree::HandleModelChanged);
        !heard) {
        return Result<void>::Failure(heard.Error());
    }

    if (auto heard =
            args_.state->Selection().OnChanged().TryAddRaw(this, &SkeletonTree::HandlePicked);
        !heard) {
        Disconnect();
        return Result<void>::Failure(heard.Error());
    }

    tree_ = Move(tree.Value());
    // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
    tree_->SetHeaderRow(header_);
    tree_->SetSelectionMode(ui::ListSelectionMode::Multi);
    tree_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateRaw(
        this, &SkeletonTree::HandleTreeSelectionChanged));
    // 이미 고른 행을 누르면 고른 것이 그대로라 위의 알림이 오지 않는다. Details는 다시 그것을
    // 보인다.
    tree_->SetOnItemClicked(Delegate<void(uint64)>::CreateLambda(
        [this](uint64) noexcept { State().Selection().NotifyPicked(); }));
    tree_->SetOnExpansionChanged(
        Delegate<void(uint64, bool)>::CreateRaw(this, &SkeletonTree::HandleExpansionChanged));
    tree_->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateRaw(this, &SkeletonTree::HandleDoubleClicked));
    tree_->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginDrag(key); }));
    args_.editing->SetOnPicked(Delegate<void()>::CreateRaw(this, &SkeletonTree::HandleEditPicked));
    Sync();
    return Result<void>::Success();
}

Result<void> SkeletonTree::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    ui::HeaderRow& row = *header.Value();
    auto ready = row.Initialize(ui::NormalFontSize);
    if (ready) {
        const auto name = row.AddColumn({.id = "Name",
                                         .label = Text(NameColumnText),
                                         .width = NameColumnWeight,
                                         .sortable = false,
                                         .hideable = false});
        ready = name ? Result<void>::Success() : Result<void>::Failure(name.Error());
    }

    if (ready) {
        const auto retarget = row.AddColumn({.id = "Retargeting",
                                             .label = Text(RetargetColumnText),
                                             .width = RetargetColumnWeight,
                                             .sortable = false,
                                             .visible = false});
        ready = retarget ? Result<void>::Success() : Result<void>::Failure(retarget.Error());
    }

    if (ready) {
        ready = AddBlendColumn(row);
    }

    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (!ready) {
        return ready;
    }

    row.SetCanSelectColumns(true);
    row.SetOnColumnsChanged(Delegate<void()>::CreateRaw(this, &SkeletonTree::HandleColumnsChanged));
    header_ = Move(header.Value());
    return Result<void>::Success();
}

void SkeletonTree::Disconnect() noexcept {
    if (args_.state) {
        (void)args_.state->OnModelChanged().RemoveAll(this);
        (void)args_.state->Selection().OnChanged().RemoveAll(this);
    }

    if (tree_) {
        args_.editing->SetOnPicked({});
        rename_.Cancel();
        blendRename_.Cancel();
        CancelEditing();
        CancelBlendCells();
    }
}

// ---- 열 ----

void SkeletonTree::SetRetargetingShown(bool shown) noexcept {
    WarnTree(header_->SetColumnVisible(SkeletonRetargetColumn, shown),
             "show its retargeting column");
}

bool SkeletonTree::IsRetargetingShown() const noexcept {
    return header_ && header_->IsColumnVisible(SkeletonRetargetColumn);
}

void SkeletonTree::HandleColumnsChanged() noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index)); row != nullptr) {
            row->SyncColumns();
        }
    }
}

// ---- 거르기 ----

Result<void> SkeletonTree::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

void SkeletonTree::SetBoneFilter(SkeletonBoneFilter filter) noexcept {
    boneFilter_ = filter;
    Sync();
}

void SkeletonTree::ToggleOption(SkeletonViewFlag flag) noexcept {
    // 실패는 옵션이 Warning으로 남긴다.
    (void)args_.options->Toggle(flag);
    Sync();
}

bool SkeletonTree::IsSearching() const noexcept {
    return !searchText_.View().TrimAscii().IsEmpty();
}

Result<void> SkeletonTree::Collect() noexcept {
    const SkeletonModel& model = State().Model();
    if (auto assigned = keys_.Assign(model); !assigned) {
        return assigned;
    }

    const SkeletonViewSettings view = args_.options->Value();
    return filter_.Apply(model, {.text = searchText_.View(),
                                 .bones = boneFilter_,
                                 .sockets = State().SocketFilter(),
                                 .flatten = view.flattenWhenFiltering,
                                 .hideParents = view.hideParentsWhenFiltering});
}

void SkeletonTree::Sync() noexcept {
    if (!tree_) {
        return;
    }

    itemsRevision_ = State().ItemsRevision();
    syncing_ = true;
    if (auto collected = Collect(); !collected) {
        WarnTree(collected, "read the bones and sockets");
        // 옛 모델의 번호로 행을 찾지 않게 비운다.
        (void)filter_.Apply(SkeletonModel(allocator_), {});
    }

    // 행을 반납하면 초점을 잃은 칸이 확정한다. 고치던 소켓이나 본이 없어졌을 수도 있으므로 먼저
    // 버린다.
    CancelEditing();
    CancelBlendCells();
    DropMissingBlendProfile();
    SyncBlendHeader();
    ApplyExpansion();
    tree_->Refresh();
    syncing_ = false;
    ShowPicked();
    InvalidateLayout();
}

void SkeletonTree::ApplyExpansion() noexcept {
    const bool searching = IsSearching();
    const uint32 count = static_cast<uint32>(State().Model().Items().Size());
    for (uint32 item = 0; item < count; ++item) {
        if (!filter_.IsVisible(item) || filter_.ChildrenOf(item).IsEmpty()) {
            continue;
        }

        const uint64 key = keys_.KeyOf(item);
        if (auto set = tree_->SetExpanded(key, searching || !collapsed_.Contains(key)); !set) {
            WarnTree(set, "expand its items");
            return;
        }
    }
}

void SkeletonTree::HandleExpansionChanged(uint64 key, bool expanded) noexcept {
    if (syncing_) {
        return;
    }

    // 찾는 동안 접은 것은 글을 비우면 잊는다.
    if (!IsSearching()) {
        if (expanded) {
            (void)collapsed_.Erase(key);
        } else if (auto added = collapsed_.Add(key); !added) {
            WarnTree(Result<void>::Failure(added.Error()), "remember a collapsed item");
        }
    }

    // 접힌 동안 트리가 뺀 행이 다시 보인다.
    if (expanded) {
        ShowPicked();
    }
}

// ---- 고르기 ----

bool SkeletonTree::TreeShowsPicked() const noexcept {
    usize shown = 0;
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        const uint32 item = State().Model().Find(picked);
        if (item == NoSkeletonItem || !tree_->FindIndex(keys_.KeyOf(item))) {
            continue;
        }

        if (!tree_->IsSelected(keys_.KeyOf(item))) {
            return false;
        }

        ++shown;
    }

    return tree_->SelectedKeys().Size() == shown;
}

void SkeletonTree::ShowPicked() noexcept {
    // 같으면 두어 Shift 범위의 기준을 지킨다.
    if (TreeShowsPicked()) {
        return;
    }

    syncing_ = true;
    tree_->ClearSelection();
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        const uint32 item = State().Model().Find(picked);
        // 거르기나 접힌 부모로 보이지 않는 항목은 고른 채로 둔다.
        if (item != NoSkeletonItem && tree_->FindIndex(keys_.KeyOf(item))) {
            WarnTree(tree_->SetItemSelection(keys_.KeyOf(item), true), "show its selection");
        }
    }

    syncing_ = false;
}

void SkeletonTree::HandlePicked() noexcept {
    if (!tree_ || picking_) {
        return;
    }

    RevealPicked();
    ShowPicked();
}

void SkeletonTree::RevealPicked() noexcept {
    const Span<const SkeletonItemRef> picked = State().Selection().Items();
    for (const SkeletonItemRef& ref : picked) {
        OpenParents(State().Model().Find(ref));
    }

    if (!picked.IsEmpty()) {
        ScrollTo(State().Model().Find(picked[picked.Size() - 1]));
    }
}

void SkeletonTree::RevealItem(uint32 item) noexcept {
    OpenParents(item);
    ScrollTo(item);
}

void SkeletonTree::OpenParents(uint32 item) noexcept {
    syncing_ = true;
    for (uint32 parent = filter_.ParentOf(item); parent != NoSkeletonItem;
         parent = filter_.ParentOf(parent)) {
        const uint64 key = keys_.KeyOf(parent);
        (void)collapsed_.Erase(key);
        WarnTree(tree_->SetExpanded(key, true), "open the parents of an item");
    }

    syncing_ = false;
}

void SkeletonTree::ScrollTo(uint32 item) noexcept {
    if (!filter_.IsVisible(item)) {
        return;
    }

    if (const auto row = tree_->FindIndex(keys_.KeyOf(item)); row) {
        WarnTree(tree_->ScrollIndexIntoView(row.Value()), "scroll to an item");
    }
}

void SkeletonTree::HandleTreeSelectionChanged(ui::SelectionCause cause) noexcept {
    // Direct는 상태를 따라간 것이거나 접혀서 없어진 행을 트리가 뺀 것이다.
    if (syncing_ || cause == ui::SelectionCause::Direct) {
        return;
    }

    Array<SkeletonItemRef> picked(allocator_);
    // Ctrl은 하나를 더하거나 뺀다. 보이지 않아 트리가 모르는 것은 그대로 둔다.
    Result<void> read = IsControlHeld() ? AppendHiddenPicks(picked) : Result<void>::Success();
    for (const uint64 key : tree_->SelectedKeys()) {
        const uint32 item = keys_.ItemOf(key);
        if (read && item != NoSkeletonItem) {
            read = picked.TryPushBack(State().Model().Items()[item].ref);
        }
    }

    if (!read) {
        WarnTree(read, "read its selection");
        ShowPicked();
        return;
    }

    // 상태가 알려도 트리는 이미 그것을 보인다.
    picking_ = true;
    State().Selection().Select(Move(picked));
    picking_ = false;
    ShowPicked();
}

Result<void> SkeletonTree::AppendHiddenPicks(Array<SkeletonItemRef>& out) const noexcept {
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        const uint32 item = State().Model().Find(picked);
        if (item == NoSkeletonItem || tree_->FindIndex(keys_.KeyOf(item))) {
            continue;
        }

        if (auto added = out.TryPushBack(picked); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SkeletonTree::IsControlHeld() const noexcept {
    const ui::Application* const app = ui::Application::Find(*this);
    return app != nullptr && app->IsControlDown(app->LastInputUser());
}

// ---- 행 ----

uint32 SkeletonTree::RootCount() const noexcept {
    return static_cast<uint32>(filter_.Roots().Size());
}

uint64 SkeletonTree::RootKey(uint32 index) const noexcept {
    return keys_.KeyOf(filter_.Roots()[index]);
}

uint32 SkeletonTree::ChildCount(uint64 parent) const noexcept {
    const uint32 item = keys_.ItemOf(parent);
    return item != NoSkeletonItem ? static_cast<uint32>(filter_.ChildrenOf(item).Size()) : 0;
}

uint64 SkeletonTree::ChildKey(uint64 parent, uint32 index) const noexcept {
    return keys_.KeyOf(filter_.ChildrenOf(keys_.ItemOf(parent))[index]);
}

Result<SharedPtr<ui::Element>> SkeletonTree::CreateRow(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<SkeletonTreeRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return ElementResult::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    return ElementResult::Success(Move(row.Value()));
}

Result<void> SkeletonTree::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<SkeletonTreeRow&>(row).Bind(item);
}

SkeletonTreeRow* SkeletonTree::FindRow(uint32 item) const noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index));
        if (row != nullptr && keys_.ItemOf(row->Item().key) == item) {
            return row;
        }
    }

    return nullptr;
}

// ---- 배치 ----

Vec2 SkeletonTree::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> SkeletonTree::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!tree_) {
        return Result<void>::Success();
    }

    // 메뉴 자리는 열 때 준 점이다(크기 없는 anchor).
    if (auto placed =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const float top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
    if (auto placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    return tree_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, geometry.size.y - top}, {1, 0, 0, 1, 0, top}, {}, {}));
}

} // namespace rocks::editor
