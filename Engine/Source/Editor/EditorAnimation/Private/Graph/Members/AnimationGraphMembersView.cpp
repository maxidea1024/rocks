#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMembersView.h"

#include "../../EditorAnimationLog.h"
#include "../Live/AnimationGraphLive.h"
#include "AnimationGraphMemberRow.h"
#include "AnimationGraphMembersRowMetrics.h"
#include "AnimationGraphMembersSectionRow.h"

#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeActivity.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Members 탭의 목록 부분이다: 시작과 끝, 배치, 다시 채우기, 검색, 선택, 이름 칸 열기.
namespace rocks::editor {

namespace animation_graph_members_view {

// 이름 칸을 열 줄이 생기기를 기다리는 프레임 수다.
constexpr uint32 RenameMaxFrames = 8;
constexpr float TopRowGap = 4.0f;

constexpr TextLiteral UnnamedText = Loc("AnimationGraphEditor.Members.Unnamed", "(Unnamed)");
constexpr TextLiteral AddText = Loc("AnimationGraphEditor.Members.Add", "Add");
constexpr TextLiteral SearchHint = Loc("AnimationGraphEditor.Members.SearchHint", "Search");

void WarnFailure(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation,
                     "The animation graph members panel could not {Action} ({Error})", action,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace animation_graph_members_view

AnimationGraphMembersView::AnimationGraphMembersView(Allocator& allocator,
                                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), model_(allocator),
      source_(*this), assetName_(allocator), question_(allocator), request_(allocator),
      expandedBefore_(allocator), fresh_(allocator) {
}

AnimationGraphMembersView::~AnimationGraphMembersView() noexcept {
    Stop();
}

Result<void> AnimationGraphMembersView::Start(AnimationGraphMembersArgs&& args) noexcept {
    if (started_ || tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.packages == nullptr || args.nodes == nullptr || args.edits == nullptr ||
        args.graphs == nullptr || args.signatures == nullptr || !args.model || !args.active ||
        !args.active->canvas.Lock() || !args.reveal.IsBound() || !args.openGraph.IsBound() ||
        args.asset.IsNull() || args.object.IsNull() || args.generic == nullptr ||
        args.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto ready = BuildLayout();
    if (ready) {
        ready = BuildCommands();
    }

    if (ready) {
        ready = args_.model->AddListener(*this);
    }

    if (!ready) {
        args_ = {};
        return ready;
    }

    started_ = true;
    shownEditable_ = CanEdit();
    add_->SetEnabled(shownEditable_);
    SyncFresh();
    Rebuild();
    // 주 그래프는 펼쳐 둔다. 나머지 그래프는 사용자가 펼친다.
    if (!model_.Members().IsEmpty()) {
        animation_graph_members_view::WarnFailure(tree_->SetExpanded(model_.Members()[0].key, true),
                                                  "expand the main graph");
    }

    return Result<void>::Success();
}

void AnimationGraphMembersView::Stop() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    question_.Cancel();
    hook_ = {};
    request_.kind = RequestKind::None;
    search_->ResetCallbacks();
    menu_->DisconnectMenu();
    add_->DisconnectMenu();
    args_.model->RemoveListener(*this);
    // 줄이 등록부를 읽지 않게 목록을 비운다. 요소는 독 영역의 탭이 더 오래 쥔다.
    model_.Clear();
    tree_->Refresh();
    args_ = {};
    fresh_.Clear();
    renameKey_ = NoAnimationGraphMemberKey;
    menuKey_ = NoAnimationGraphMemberKey;
    rebuildPending_ = false;
}

Result<void> AnimationGraphMembersView::BuildLayout() noexcept {
    using namespace animation_graph_members_view;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!column || !top || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = BuildSearch();
    if (ready) {
        ready = BuildTree();
    }

    if (ready) {
        ready = top.Value()->TryAddSlot(
            add_, {.before = TopRowGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = top.Value()->TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                                  .before = TopRowGap,
                                                  .after = TopRowGap,
                                                  .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(top.Value(), {.before = TopRowGap, .after = TopRowGap});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (ready) {
        ready = TryAddChild(menu.Value());
    }

    if (ready) {
        menu.Value()->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateRaw(
            this, &AnimationGraphMembersView::MakeContextMenu));
        column_ = column.Value();
        menu_ = menu.Value();
    }

    return ready;
}

Result<void> AnimationGraphMembersView::BuildSearch() noexcept {
    using namespace animation_graph_members_view;
    auto add = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, ClipboardPlatform());
    if (!add || !search) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    add_ = add.Value();
    search_ = search.Value();
    auto ready = add_->Initialize({.kind = ui::ActionButtonKind::Positive,
                                   .text = Text(AddText),
                                   .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                       this, &AnimationGraphMembersView::MakeAddMenu)});
    return ready ? search_->Initialize({.hint = Text(SearchHint),
                                        .onTextChanged = Delegate<void(StringView)>::CreateRaw(
                                            this, &AnimationGraphMembersView::ApplyFilter)})
                 : Move(ready);
}

Result<void> AnimationGraphMembersView::BuildTree() noexcept {
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree_ = tree.Value();
    auto ready = tree_->SetRowHeight(AnimationGraphMemberRowHeight);
    for (uint32 kind = 0; ready && kind < AnimationGraphMemberKindCount; ++kind) {
        ready = tree_->SetExpanded(
            AnimationGraphMembersModel::SectionKey(static_cast<AnimationGraphMemberKind>(kind)),
            true);
    }

    tree_->SetSelectionMode(ui::ListSelectionMode::Single);
    // 줄이 바탕을 그린다.
    tree_->SetRowPainting(ui::ListRowPainting::TextColor);
    tree_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateRaw(
        this, &AnimationGraphMembersView::OnTreeSelectionChanged));
    tree_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda(
        [this](uint64 key) noexcept { Activate(key, CommandUser()); }));
    tree_->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginMemberDrag(key); }));
    return ready;
}

void AnimationGraphMembersView::Update() noexcept {
    if (!started_) {
        return;
    }

    SyncFresh();
    if (IsStale() && !MustWait()) {
        Rebuild();
    }

    if (CanEdit() != shownEditable_) {
        shownEditable_ = CanEdit();
        add_->SetEnabled(shownEditable_);
        tree_->Refresh();
    }

    ShowRunning();
    AskPending();
    OpenPendingName();
}

bool AnimationGraphMembersView::NeedsUpdate() const noexcept {
    // 끌기와 이름 고치기는 그 끝이 프레임을 부른다.
    return started_ && ((IsStale() && !MustWait()) || renameKey_ != NoAnimationGraphMemberKey ||
                        request_.waits || CanEdit() != shownEditable_);
}

SharedPtr<GraphCanvas> AnimationGraphMembersView::Canvas() const noexcept {
    return args_.active ? args_.active->canvas.Lock() : SharedPtr<GraphCanvas>();
}

bool AnimationGraphMembersView::CanEdit() const noexcept {
    return started_ && !args_.model->IsClosed() && !args_.model->IsReadOnly();
}

Text AnimationGraphMembersView::DisplayName(StringView name) noexcept {
    return name.IsEmpty() ? Text(animation_graph_members_view::UnnamedText) : Text::FromValue(name);
}

const AnimationGraphCatalog& AnimationGraphMembersView::Catalog() const noexcept {
    return args_.nodes->Catalog();
}

ui::Platform AnimationGraphMembersView::ClipboardPlatform() const noexcept {
    const SharedPtr<GraphCanvas> canvas = Canvas();
    ui::Platform used = canvas ? canvas->Clipboard().platform : ui::Platform{};
    if (used.readClipboardText == nullptr) {
        used.readClipboardText = &platform::ReadClipboardText;
    }

    if (used.writeClipboardText == nullptr) {
        used.writeClipboardText = &platform::WriteClipboardText;
    }

    return used;
}

void AnimationGraphMembersView::SetAssetName(StringView name) noexcept {
    if (assetName_.View() == name) {
        return;
    }

    animation_graph_members_view::WarnFailure(assetName_.TryAssign(name), "keep the asset name");
    rebuildPending_ = started_;
}

void AnimationGraphMembersView::OnModelChanged(const nodegraph::GraphChangeBatch&, bool) noexcept {
    // 통지 안에서는 문서를 읽지 않는다.
    rebuildPending_ = true;
}

void AnimationGraphMembersView::OnModelClosed() noexcept {
    // 물은 멤버가 사라졌다.
    question_.Cancel();
    request_.kind = RequestKind::None;
    request_.waits = false;
    model_.Clear();
    tree_->Refresh();
    rebuildPending_ = false;
    renameKey_ = NoAnimationGraphMemberKey;
}

bool AnimationGraphMembersView::IsStale() const noexcept {
    if (args_.model->IsClosed()) {
        return false;
    }

    // 파라미터는 그래프 밖의 필드라 그래프의 통지가 없다.
    const EditorPackageInfo* const package = args_.packages->Find(args_.asset);
    return rebuildPending_ || (package != nullptr && package->generation != readGeneration_);
}

bool AnimationGraphMembersView::MustWait() const noexcept {
    return args_.model->InteractionOwner() != nullptr || IsRenaming();
}

bool AnimationGraphMembersView::IsRenaming() const noexcept {
    for (usize at = 0; at < tree_->ChildCount(); ++at) {
        const auto* row = ui::ElementCast<AnimationGraphMemberRow>(tree_->ChildAt(at));
        if (row != nullptr && row->Label()->IsInEditMode()) {
            return true;
        }
    }

    return false;
}

void AnimationGraphMembersView::SyncRows() noexcept {
    if (started_ && IsStale()) {
        Rebuild();
    }
}

void AnimationGraphMembersView::Rebuild() noexcept {
    // 읽지 못해도 같은 상태를 프레임마다 다시 읽지 않는다. 다음 변경이 다시 건다.
    rebuildPending_ = false;
    const EditorPackageInfo* const package = args_.packages->Find(args_.asset);
    readGeneration_ = package != nullptr ? package->generation : readGeneration_;
    bool changed = false;
    const auto read = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            auto rebuilt = model_.Rebuild({.view = members.view,
                                           .layout = members.layout,
                                           .context = members.context,
                                           .presenter = Canvas()->PinPresenter().Get(),
                                           .assetName = assetName_.View()});
            changed = rebuilt && rebuilt.Value();
            return rebuilt ? Result<void>::Success() : Result<void>::Failure(rebuilt.Error());
        });
    if (!read) {
        animation_graph_members_view::WarnFailure(read, "list the members");
        return;
    }

    if (changed) {
        tree_->Refresh();
        if (model_.IsFiltered()) {
            // 새로 맞은 줄도 보인다.
            animation_graph_members_view::WarnFailure(tree_->ExpandAll(), "show the found members");
        }
    }

    if (model_.Find(renameKey_) == nullptr) {
        // 이름을 고치기 전에 되돌린 멤버다.
        renameKey_ = NoAnimationGraphMemberKey;
    }
}

void AnimationGraphMembersView::ApplyFilter(StringView text) noexcept {
    using namespace animation_graph_members_view;
    if (!started_) {
        return;
    }

    const bool wasFiltered = model_.IsFiltered();
    const bool isFiltered = !text.TrimAscii().IsEmpty();
    if (!wasFiltered && isFiltered) {
        expandedBefore_.Clear();
        Result<void> kept = Result<void>::Success();
        const auto keep = [&](uint64 key) noexcept {
            if (kept && tree_->IsExpanded(key)) {
                kept = expandedBefore_.TryPushBack(key);
            }
        };
        for (uint64 section = 1; section <= AnimationGraphMemberKindCount; ++section) {
            keep(section);
        }

        for (const AnimationGraphMember& member : model_.Members()) {
            keep(member.key);
        }

        WarnFailure(kept, "keep the expanded rows");
    }

    if (auto filtered = model_.SetFilter(text); !filtered) {
        WarnFailure(filtered, "search the members");
        return;
    }

    tree_->Refresh();
    if (isFiltered) {
        WarnFailure(tree_->ExpandAll(), "show the found members");
    } else if (wasFiltered) {
        tree_->CollapseAll();
        for (const uint64 key : expandedBefore_) {
            WarnFailure(tree_->SetExpanded(key, true), "expand a member");
        }

        // 찾은 것을 고른 채 검색을 지우면 그것이 보이게 한다.
        RevealMember(SelectedKey());
    }
}

void AnimationGraphMembersView::ClearSearch() noexcept {
    animation_graph_members_view::WarnFailure(search_->SetText({}), "clear the search");
    ApplyFilter({});
}

uint64 AnimationGraphMembersView::SelectedKey() const noexcept {
    const Optional<uint64> selected = tree_ ? tree_->SelectedKey() : Optional<uint64>();
    return selected && model_.IsShown(*selected) ? *selected : NoAnimationGraphMemberKey;
}

void AnimationGraphMembersView::OnTreeSelectionChanged(ui::SelectionCause cause) noexcept {
    // 다시 채움이 없어진 줄을 뺀 것은 사용자가 고른 것이 아니다.
    if (syncing_ || !started_ || cause == ui::SelectionCause::Direct ||
        SelectedKey() == NoAnimationGraphMemberKey) {
        return;
    }

    syncing_ = true;
    Canvas()->ClearSelection();
    syncing_ = false;
}

void AnimationGraphMembersView::OnGraphSelectionChanged() noexcept {
    if (!syncing_ && started_ && !Canvas()->Selection().IsEmpty()) {
        SelectSilently(NoAnimationGraphMemberKey);
    }
}

void AnimationGraphMembersView::SelectSilently(uint64 key) noexcept {
    const bool before = syncing_;
    syncing_ = true;
    tree_->ClearSelection();
    if (key != NoAnimationGraphMemberKey) {
        RevealMember(key);
        animation_graph_members_view::WarnFailure(tree_->SetItemSelection(key, true),
                                                  "select a member");
    }

    syncing_ = before;
}

void AnimationGraphMembersView::SelectMember(uint64 key) noexcept {
    if (!started_ || !model_.IsShown(key)) {
        return;
    }

    SelectSilently(key);
    syncing_ = true;
    Canvas()->ClearSelection();
    syncing_ = false;
}

void AnimationGraphMembersView::ShowNew(uint64 key) noexcept {
    if (!model_.IsShown(key)) {
        ClearSearch();
    }

    SelectMember(key);
}

void AnimationGraphMembersView::RevealMember(uint64 key) noexcept {
    const AnimationGraphMember* member = model_.Find(key);
    if (member == nullptr) {
        return;
    }

    Result<void> revealed = Result<void>::Success();
    while (revealed && member != nullptr) {
        revealed = tree_->SetExpanded(member->parent, true);
        member = model_.Find(member->parent);
    }

    if (revealed) {
        auto index = tree_->FindIndex(key);
        revealed = index ? tree_->ScrollIndexIntoView(index.Value())
                         : Result<void>::Failure(index.Error());
    }

    animation_graph_members_view::WarnFailure(revealed, "show a member");
}

AnimationGraphMemberRow* AnimationGraphMembersView::RowFor(uint64 key) const noexcept {
    for (usize at = 0; tree_ && at < tree_->ChildCount(); ++at) {
        auto* row = ui::ElementCast<AnimationGraphMemberRow>(tree_->ChildAt(at));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

bool AnimationGraphMembersView::IsRunning(uint64 key) const noexcept {
    const AnimationGraphMember* const member = model_.Find(key);
    if (args_.live == nullptr || member == nullptr ||
        member->kind != AnimationGraphMemberKind::Graph) {
        return false;
    }

    const Guid owner = member->place.node;
    return owner == Guid{}
               ? args_.live->IsShowing()
               : args_.live->Values().Activity(owner).kind == GraphNodeActivityKind::Running;
}

void AnimationGraphMembersView::ShowRunning() noexcept {
    if (args_.live == nullptr || shownLive_ == args_.live->FrameRevision()) {
        return;
    }

    // 줄은 다시 묶일 때 스스로 묻는다.
    shownLive_ = args_.live->FrameRevision();
    for (usize at = 0; at < tree_->ChildCount(); ++at) {
        if (auto* row = ui::ElementCast<AnimationGraphMemberRow>(tree_->ChildAt(at))) {
            row->SetRunning(IsRunning(row->Key()));
        }
    }
}

uint64 AnimationGraphMembersView::RowKeyAt(Vec2 window) const noexcept {
    if (!tree_->GetGeometry().Contains(window)) {
        return NoAnimationGraphMemberKey;
    }

    for (usize at = 0; at < tree_->ChildCount(); ++at) {
        ui::Element* const child = tree_->ChildAt(at);
        const auto* row = ui::ElementCast<AnimationGraphMemberRow>(child);
        if (row != nullptr && child->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return NoAnimationGraphMemberKey;
}

uint32 AnimationGraphMembersView::CommandUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

void AnimationGraphMembersView::ToggleSection(uint64 key) noexcept {
    animation_graph_members_view::WarnFailure(tree_->SetExpanded(key, !tree_->IsExpanded(key)),
                                              "expand a section");
}

void AnimationGraphMembersView::BeginRename(uint64 key, uint32 user) noexcept {
    const AnimationGraphMember* const member = model_.Find(key);
    if (!CanEdit() || member == nullptr || !member->canRename) {
        return;
    }

    // 메뉴가 닫혀 초점이 돌아온 뒤, 새 줄이 생긴 뒤에 연다.
    RevealMember(key);
    renameKey_ = key;
    renameUser_ = user;
    renameFrames_ = 0;
}

void AnimationGraphMembersView::OpenPendingName() noexcept {
    if (renameKey_ == NoAnimationGraphMemberKey) {
        return;
    }

    // 줄은 다시 채운 뒤의 배치에서 생긴다. 그때까지 프레임마다 본다.
    AnimationGraphMemberRow* const row = tree_->IsRefreshPending() ? nullptr : RowFor(renameKey_);
    if (row != nullptr) {
        renameKey_ = NoAnimationGraphMemberKey;
        row->Label()->EnterEditingMode(renameUser_);
    } else if (++renameFrames_ > animation_graph_members_view::RenameMaxFrames) {
        Log::Warning(LogEditorAnimation,
                     "The member of the animation graph {Asset} has no visible row to rename",
                     args_.asset);
        renameKey_ = NoAnimationGraphMemberKey;
    }
}

Vec2 AnimationGraphMembersView::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationGraphMembersView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    auto arranged =
        column_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 문맥 메뉴는 여는 지점을 OpenAt이 준다. 원점에 크기 0으로 둔다.
    return arranged ? menu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}))
                    : Move(arranged);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
