#include <SkeletonView/SkeletonTreeView.h>

#include "SkeletonViewLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonTreeRowView.h>
#include <UiCore/KeyChord.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_tree_view_file {

namespace {

constexpr TextLiteral NameColumnText = Loc("SkeletonTree.Column.Name", "Name");
constexpr TextLiteral BoneActionsHeading =
    Loc("SkeletonTree.BoneActionsHeading", "Selected Bone Actions");
constexpr TextLiteral CopyBoneNamesText = Loc("SkeletonTree.CopyBoneNames", "Copy Bone Names");
constexpr TextLiteral CopyBoneNamesToolTip =
    Loc("SkeletonTree.CopyBoneNamesToolTip", "Copy selected bone names to clipboard");

constexpr StringView CopiedNameSeparator = "\r\n";

void WarnTree(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogSkeletonView, "The skeleton tree could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_tree_view_file

using namespace skeleton_tree_view_file;

SkeletonTreeView::SkeletonTreeView(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), filter_(allocator), keys_(allocator),
      collapsed_(allocator), searchText_(allocator) {
}

SkeletonTreeView::~SkeletonTreeView() noexcept {
    SkeletonTreeView::Disconnect();
    if (tree_) {
        tree_->SetOnSelectionChanged({});
        tree_->SetOnItemClicked({});
        tree_->SetOnExpansionChanged({});
    }

    if (header_) {
        header_->SetOnColumnsChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

Result<void> SkeletonTreeView::Initialize(Args&& args) noexcept {
    if (tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.source || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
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
            args_.source->OnModelChanged().TryAddRaw(this, &SkeletonTreeView::HandleModelChanged);
        !heard) {
        return Result<void>::Failure(heard.Error());
    }

    if (auto heard =
            args_.source->Selection().OnChanged().TryAddRaw(this, &SkeletonTreeView::HandlePicked);
        !heard) {
        Disconnect();
        return Result<void>::Failure(heard.Error());
    }

    tree_ = Move(tree.Value());
    // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
    tree_->SetHeaderRow(header_);
    tree_->SetSelectionMode(ui::ListSelectionMode::Multi);
    tree_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateRaw(
        this, &SkeletonTreeView::HandleTreeSelectionChanged));
    // 이미 고른 행을 누르면 고른 것이 그대로라 위의 알림이 오지 않는다. Details는 다시 그것을
    // 보인다.
    tree_->SetOnItemClicked(Delegate<void(uint64)>::CreateLambda(
        [this](uint64) noexcept { Source().Selection().NotifyPicked(); }));
    tree_->SetOnExpansionChanged(
        Delegate<void(uint64, bool)>::CreateRaw(this, &SkeletonTreeView::HandleExpansionChanged));
    Sync();
    return Result<void>::Success();
}

Result<void> SkeletonTreeView::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    ui::HeaderRow& row = *header.Value();
    auto ready = row.Initialize(ui::NormalFontSize);
    if (ready) {
        const auto name = row.AddColumn(
            {.id = "Name",
             .label = args_.nameText.IsEmpty() ? Text(NameColumnText) : args_.nameText.Clone(),
             .width = args_.nameWeight,
             .sortable = false,
             .hideable = false});
        ready = name ? Result<void>::Success() : Result<void>::Failure(name.Error());
    }

    if (ready) {
        ready = AddColumns(row);
    }

    if (ready) {
        ready = TryAddChild(header.Value());
    }

    if (!ready) {
        return ready;
    }

    row.SetOnColumnsChanged(
        Delegate<void()>::CreateRaw(this, &SkeletonTreeView::HandleColumnsChanged));
    header_ = Move(header.Value());
    return Result<void>::Success();
}

void SkeletonTreeView::Disconnect() noexcept {
    if (args_.source) {
        (void)args_.source->OnModelChanged().RemoveAll(this);
        (void)args_.source->Selection().OnChanged().RemoveAll(this);
    }
}

// ---- 이어받는 쪽의 자리 ----

Result<void> SkeletonTreeView::AddColumns(ui::HeaderRow&) noexcept {
    return Result<void>::Success();
}

Result<SharedPtr<SkeletonTreeRowView>> SkeletonTreeView::MakeRow(Allocator& allocator) noexcept {
    return SharedPtr<SkeletonTreeRowView>::TryMake(allocator, allocator, *this);
}

void SkeletonTreeView::PrepareRows() noexcept {
}

void SkeletonTreeView::HandleProfilesChanged() noexcept {
}

void SkeletonTreeView::HandleColumnsChanged() noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<SkeletonTreeRowView>(tree_->ChildAt(index));
            row != nullptr) {
            row->SyncColumns();
        }
    }
}

// ---- 거르기 ----

Result<void> SkeletonTreeView::SetSearchText(StringView text) noexcept {
    String next(allocator_);
    if (auto copied = next.TryAssign(text); !copied) {
        return copied;
    }

    searchText_ = Move(next);
    Sync();
    return Result<void>::Success();
}

void SkeletonTreeView::SetBoneFilter(SkeletonBoneFilter filter) noexcept {
    boneFilter_ = filter;
    Sync();
}

void SkeletonTreeView::ToggleOption(SkeletonViewFlag flag) noexcept {
    Source().ToggleOption(flag);
    Sync();
}

bool SkeletonTreeView::IsSearching() const noexcept {
    return !searchText_.View().TrimAscii().IsEmpty();
}

Result<void> SkeletonTreeView::Collect() noexcept {
    const SkeletonModel& model = Source().Model();
    if (auto assigned = keys_.Assign(model); !assigned) {
        return assigned;
    }

    Array<bool> hidden(allocator_);
    if (auto sized = hidden.TryResize(model.Items().Size()); !sized) {
        return sized;
    }

    for (uint32 item = 0; item < hidden.Size(); ++item) {
        hidden[item] = IsItemHidden(item);
    }

    Array<bool> found(allocator_);
    if (const StringView text = searchText_.View().TrimAscii(); !text.IsEmpty()) {
        if (auto sized = found.TryResize(hidden.Size()); !sized) {
            return sized;
        }

        for (uint32 item = 0; item < found.Size(); ++item) {
            found[item] = IsItemFound(item, text);
        }
    }

    const SkeletonViewSettings view = Source().Options();
    return filter_.Apply(model, {.text = searchText_.View(),
                                 .bones = boneFilter_,
                                 .sockets = Source().SocketFilter(),
                                 .flatten = view.flattenWhenFiltering,
                                 .hideParents = view.hideParentsWhenFiltering,
                                 .hidden = hidden.View(),
                                 .found = found.View()});
}

bool SkeletonTreeView::IsItemHidden(uint32) const noexcept {
    return false;
}

bool SkeletonTreeView::IsItemFound(uint32 item, StringView text) const noexcept {
    return Source().Model().TextOf(item).Contains(text);
}

void SkeletonTreeView::RefreshFilter() noexcept {
    Sync();
}

void SkeletonTreeView::HandleModelChanged() noexcept {
    if (!tree_ || Source().ItemsRevision() != itemsRevision_) {
        Sync();
        return;
    }

    HandleProfilesChanged();
}

void SkeletonTreeView::Sync() noexcept {
    if (!tree_) {
        return;
    }

    itemsRevision_ = Source().ItemsRevision();
    syncing_ = true;
    if (auto collected = Collect(); !collected) {
        WarnTree(collected, "read the bones and sockets");
        // 옛 모델의 번호로 행을 찾지 않게 비운다.
        (void)filter_.Apply(SkeletonModel(allocator_), {});
    }

    PrepareRows();
    ApplyExpansion();
    tree_->Refresh();
    syncing_ = false;
    ShowPicked();
    InvalidateLayout();
}

void SkeletonTreeView::ApplyExpansion() noexcept {
    const bool searching = IsSearching();
    const uint32 count = static_cast<uint32>(Source().Model().Items().Size());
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

void SkeletonTreeView::HandleExpansionChanged(uint64 key, bool expanded) noexcept {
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

bool SkeletonTreeView::TreeShowsPicked() const noexcept {
    usize shown = 0;
    for (const SkeletonItemRef& picked : Source().Selection().Items()) {
        const uint32 item = Source().Model().Find(picked);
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

void SkeletonTreeView::ShowPicked() noexcept {
    // 같으면 두어 Shift 범위의 기준을 지킨다.
    if (TreeShowsPicked()) {
        return;
    }

    syncing_ = true;
    tree_->ClearSelection();
    for (const SkeletonItemRef& picked : Source().Selection().Items()) {
        const uint32 item = Source().Model().Find(picked);
        // 거르기나 접힌 부모로 보이지 않는 항목은 고른 채로 둔다.
        if (item != NoSkeletonItem && tree_->FindIndex(keys_.KeyOf(item))) {
            WarnTree(tree_->SetItemSelection(keys_.KeyOf(item), true), "show its selection");
        }
    }

    syncing_ = false;
}

void SkeletonTreeView::HandlePicked() noexcept {
    if (!tree_ || picking_) {
        return;
    }

    RevealPicked();
    ShowPicked();
}

void SkeletonTreeView::RevealPicked() noexcept {
    const Span<const SkeletonItemRef> picked = Source().Selection().Items();
    for (const SkeletonItemRef& ref : picked) {
        OpenParents(Source().Model().Find(ref));
    }

    if (!picked.IsEmpty()) {
        ScrollTo(Source().Model().Find(picked[picked.Size() - 1]));
    }
}

void SkeletonTreeView::RevealItem(uint32 item) noexcept {
    OpenParents(item);
    ScrollTo(item);
}

void SkeletonTreeView::OpenParents(uint32 item) noexcept {
    syncing_ = true;
    for (uint32 parent = filter_.ParentOf(item); parent != NoSkeletonItem;
         parent = filter_.ParentOf(parent)) {
        const uint64 key = keys_.KeyOf(parent);
        (void)collapsed_.Erase(key);
        WarnTree(tree_->SetExpanded(key, true), "open the parents of an item");
    }

    syncing_ = false;
}

void SkeletonTreeView::ScrollTo(uint32 item) noexcept {
    if (!filter_.IsVisible(item)) {
        return;
    }

    if (const auto row = tree_->FindIndex(keys_.KeyOf(item)); row) {
        WarnTree(tree_->ScrollIndexIntoView(row.Value()), "scroll to an item");
    }
}

void SkeletonTreeView::HandleTreeSelectionChanged(ui::SelectionCause cause) noexcept {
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
            read = picked.TryPushBack(Source().Model().Items()[item].ref);
        }
    }

    if (!read) {
        WarnTree(read, "read its selection");
        ShowPicked();
        return;
    }

    // 상태가 알려도 트리는 이미 그것을 보인다.
    picking_ = true;
    Source().Selection().Select(Move(picked));
    picking_ = false;
    ShowPicked();
}

Result<void> SkeletonTreeView::AppendHiddenPicks(Array<SkeletonItemRef>& out) const noexcept {
    for (const SkeletonItemRef& picked : Source().Selection().Items()) {
        const uint32 item = Source().Model().Find(picked);
        if (item == NoSkeletonItem || tree_->FindIndex(keys_.KeyOf(item))) {
            continue;
        }

        if (auto added = out.TryPushBack(picked); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SkeletonTreeView::IsControlHeld() const noexcept {
    const ui::Application* const app = ui::Application::Find(*this);
    return app != nullptr && app->IsControlDown(app->LastInputUser());
}

// ---- 행 ----

uint32 SkeletonTreeView::RootCount() const noexcept {
    return static_cast<uint32>(filter_.Roots().Size());
}

uint64 SkeletonTreeView::RootKey(uint32 index) const noexcept {
    return keys_.KeyOf(filter_.Roots()[index]);
}

uint32 SkeletonTreeView::ChildCount(uint64 parent) const noexcept {
    const uint32 item = keys_.ItemOf(parent);
    return item != NoSkeletonItem ? static_cast<uint32>(filter_.ChildrenOf(item).Size()) : 0;
}

uint64 SkeletonTreeView::ChildKey(uint64 parent, uint32 index) const noexcept {
    return keys_.KeyOf(filter_.ChildrenOf(keys_.ItemOf(parent))[index]);
}

Result<SharedPtr<ui::Element>> SkeletonTreeView::CreateRow(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto row = MakeRow(allocator);
    if (!row) {
        return ElementResult::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    return ElementResult::Success(Move(row.Value()));
}

Result<void> SkeletonTreeView::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<SkeletonTreeRowView&>(row).Bind(item);
}

SkeletonTreeRowView* SkeletonTreeView::FindRow(uint32 item) const noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        auto* row = ui::ElementCast<SkeletonTreeRowView>(tree_->ChildAt(index));
        if (row != nullptr && keys_.ItemOf(row->Item().key) == item) {
            return row;
        }
    }

    return nullptr;
}

// ---- 문맥 메뉴와 입력 ----

Result<void> SkeletonTreeView::BuildContextMenu() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &SkeletonTreeView::MakeContextMenu));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    contextMenu_ = Move(menu.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> SkeletonTreeView::MakeContextMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    FillContextMenu(menu);
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

bool SkeletonTreeView::HasContextMenu() const noexcept {
    for (const SkeletonItemRef& picked : Source().Selection().Items()) {
        if (!picked.IsSocket()) {
            return true;
        }
    }

    return false;
}

void SkeletonTreeView::FillContextMenu(ui::MenuBuilder& menu) noexcept {
    AddBoneActions(menu);
}

void SkeletonTreeView::AddBoneActions(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(BoneActionsHeading));
    menu.AddEntry(
        Text(CopyBoneNamesText),
        {.execute = Delegate<void()>::CreateRaw(this, &SkeletonTreeView::CopyBoneNames),
         .canExecute = Delegate<bool()>::CreateRaw(this, &SkeletonTreeView::CanCopyBoneNames),
         .toolTip = Text(CopyBoneNamesToolTip)});
}

bool SkeletonTreeView::CanCopyBoneNames() const noexcept {
    for (const SkeletonItemRef& picked : Source().Selection().Items()) {
        if (!picked.IsSocket()) {
            return args_.platform.writeClipboardText != nullptr;
        }
    }

    return false;
}

void SkeletonTreeView::CopyBoneNames() noexcept {
    if (!CanCopyBoneNames()) {
        return;
    }

    String names(allocator_);
    Result<void> written = Result<void>::Success();
    for (const SkeletonItemRef& picked : Source().Selection().Items()) {
        const uint32 item = Source().Model().Find(picked);
        if (picked.IsSocket() || item == NoSkeletonItem) {
            continue;
        }

        if (written && !names.IsEmpty()) {
            written = names.TryAppend(CopiedNameSeparator);
        }

        if (written) {
            written = names.TryAppend(Source().Model().TextOf(item));
        }
    }

    if (written) {
        written = args_.platform.writeClipboardText(names.View());
    }

    WarnTree(written, "copy the bone names");
}

ui::PointerReply SkeletonTreeView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    PickRowAt(event.position);
    ui::AffineTransform2D inverse;
    if (HasContextMenu() && GetGeometry().render.TryInverse(inverse)) {
        WarnTree(contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                      ui::FocusCause::Pointer),
                 "open its menu");
    }

    return {.handled = true};
}

void SkeletonTreeView::PickRowAt(Vec2 position) noexcept {
    // 고르지 않은 행이면 그것만 고른다. 고른 행이면 여럿을 그대로 둔다.
    for (usize index = 0; index < tree_->RowCount(); ++index) {
        const auto* row = ui::ElementCast<SkeletonTreeRowView>(tree_->ChildAt(index));
        if (row == nullptr || !row->GetGeometry().Contains(position)) {
            continue;
        }

        const uint32 item = keys_.ItemOf(row->Item().key);
        if (item == NoSkeletonItem) {
            break;
        }

        const SkeletonItemRef hit = Source().Model().Items()[item].ref;
        if (!Source().Selection().IsSelected(hit)) {
            WarnTree(Source().Selection().SelectOne(hit), "select the item under the pointer");
        }

        break;
    }
}

ui::KeyReply SkeletonTreeView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // UE SSkeletonTree와 같이 고른 행도 보이게 한다.
    if (args_.onFrame.IsBound() && key.input.type == input::InputEventType::KeyDown &&
        key.chord == ui::KeyChord{.key = input::Key::F}) {
        RevealPicked();
        args_.onFrame.Execute();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

// ---- 배치 ----

ui::HeaderRow* SkeletonTreeView::Header() const noexcept {
    return header_.Get();
}

ui::TreeView* SkeletonTreeView::List() const noexcept {
    return tree_.Get();
}

ui::MenuAnchor* SkeletonTreeView::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

Vec2 SkeletonTreeView::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> SkeletonTreeView::Arrange(const ui::Geometry& geometry) noexcept {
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
