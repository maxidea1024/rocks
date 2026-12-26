#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphMembersView.h"

#include "../EditorAudioLog.h"
#include "SoundGraphMemberRow.h"
#include "SoundGraphMembersRowMetrics.h"
#include "SoundGraphMembersSectionRow.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Members 탭의 목록 부분이다: 시작과 끝, 다시 채우기, 선택, 이름 편집 열기, 배치. 편집과 메뉴는
// SoundGraphMembersViewEdit.cpp, 끌어 놓기는 SoundGraphMembersViewDrag.cpp다.
namespace rocks::editor {

namespace {

using soundgraph::SoundGraphMemberKind;
using soundgraph::SoundGraphMemberNode;

// 이름 편집을 열 줄이 생기기를 기다리는 프레임 수다.
constexpr uint32 RenameMaxFrames = 8;

constexpr TextLiteral UnnamedText = Loc("SoundGraphEditor.Members.Unnamed", "(Unnamed)");

void WarnFailure(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAudio, "The sound graph members panel could not {Action} ({Error})",
                     action, ErrorCodeName(done.Error()));
    }
}

} // namespace

SoundGraphMembersView::SoundGraphMembersView(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), model_(allocator),
      source_(*this) {
}

SoundGraphMembersView::~SoundGraphMembersView() noexcept {
    Stop();
}

Result<void> SoundGraphMembersView::Start(const SoundGraphMembersArgs& args) noexcept {
    if (started_ || tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.packages == nullptr || args.nodes == nullptr || !args.model ||
        !args.canvas || args.asset.IsNull() || args.generic == nullptr ||
        args.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    auto ready = BuildTree();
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
    Rebuild();
    return Result<void>::Success();
}

void SoundGraphMembersView::Stop() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    onSelectionChanged_ = {};
    menu_->DisconnectMenu();
    args_.model->RemoveListener(*this);
    // 줄이 등록부를 읽지 않게 목록을 비운다. 요소는 독 영역의 탭이 더 오래 쥔다.
    model_.Clear();
    tree_->Refresh();
    args_ = {};
    renameKey_ = NoSoundGraphMemberKey;
    menuKey_ = NoSoundGraphMemberKey;
    rebuildPending_ = false;
}

Result<void> SoundGraphMembersView::BuildTree() noexcept {
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, source_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!tree || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ui::TreeView& view = *tree.Value();
    auto ready = view.SetRowHeight(MemberRowHeight);
    for (uint32 kind = 0; ready && kind < soundgraph::SoundGraphMemberKindCount; ++kind) {
        ready = view.SetExpanded(
            SoundGraphMembersModel::SectionKey(static_cast<SoundGraphMemberKind>(kind)), true);
    }

    if (ready) {
        ready = TryAddChild(tree.Value());
    }

    if (ready) {
        ready = TryAddChild(menu.Value());
    }

    if (!ready) {
        return ready;
    }

    view.SetSelectionMode(ui::ListSelectionMode::Single);
    // Space는 창의 재생 명령이다.
    view.SetSelectOnSpace(false);
    // 줄이 바탕을 그린다.
    view.SetRowPainting(ui::ListRowPainting::TextColor);
    view.SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause cause) noexcept { OnTreeSelectionChanged(cause); }));
    view.SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept { ShowMember(key); }));
    view.SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginMemberDrag(key); }));
    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateLambda([this]() noexcept { return MakeMenu(); }));
    tree_ = tree.Value();
    menu_ = menu.Value();
    return Result<void>::Success();
}

void SoundGraphMembersView::Update() noexcept {
    if (!started_) {
        return;
    }

    // 끌기 중에는 노드 자리만 바뀐다. 끝나면 한 번 다시 채운다.
    // 이름을 고치는 중이면 그 줄이 다시 만들어지지 않게 편집이 끝난 뒤에 채운다.
    if (rebuildPending_ && args_.model->InteractionOwner() == nullptr && !IsRenaming()) {
        Rebuild();
    }

    if (CanEdit() != shownEditable_) {
        shownEditable_ = CanEdit();
        tree_->Refresh();
    }

    if (renameKey_ == NoSoundGraphMemberKey) {
        return;
    }

    // 줄은 다시 채운 뒤의 배치에서 생긴다. 그때까지 프레임마다 본다.
    SoundGraphMemberRow* row = tree_->IsRefreshPending() ? nullptr : RowFor(renameKey_);
    if (row != nullptr) {
        renameKey_ = NoSoundGraphMemberKey;
        row->Label()->EnterEditingMode(renameUser_);
    } else if (++renameFrames_ > RenameMaxFrames) {
        Log::Warning(LogEditorAudio, "The sound graph member has no visible row to rename");
        renameKey_ = NoSoundGraphMemberKey;
    }
}

bool SoundGraphMembersView::IsRenaming() const noexcept {
    for (usize at = 0; at < tree_->ChildCount(); ++at) {
        const auto* row = ui::ElementCast<SoundGraphMemberRow>(tree_->ChildAt(at));
        if (row != nullptr && row->Label()->IsInEditMode()) {
            return true;
        }
    }

    return false;
}

bool SoundGraphMembersView::NeedsUpdate() const noexcept {
    if (!started_) {
        return false;
    }

    // 끌기와 이름 편집은 그 끝이 프레임을 부른다.
    const bool rebuild =
        rebuildPending_ && args_.model->InteractionOwner() == nullptr && !IsRenaming();
    return rebuild || renameKey_ != NoSoundGraphMemberKey || CanEdit() != shownEditable_;
}

bool SoundGraphMembersView::CanEdit() const noexcept {
    return started_ && !args_.model->IsReadOnly();
}

Text SoundGraphMembersView::DisplayName(StringView name) noexcept {
    return name.IsEmpty() ? Text(UnnamedText) : Text::FromValue(name);
}

const soundgraph::SoundGraphCatalog& SoundGraphMembersView::Catalog() const noexcept {
    return args_.nodes->Catalog();
}

void SoundGraphMembersView::OnModelChanged(const nodegraph::GraphChangeBatch&, bool) noexcept {
    rebuildPending_ = true;
}

void SoundGraphMembersView::OnModelClosed() noexcept {
    model_.Clear();
    tree_->Refresh();
    rebuildPending_ = false;
    renameKey_ = NoSoundGraphMemberKey;
    NotifySelection();
}

void SoundGraphMembersView::Rebuild() noexcept {
    rebuildPending_ = false;
    auto read = args_.model->Read();
    auto changed = read ? model_.Rebuild(read.Value().Document(), Catalog())
                        : Result<bool>::Failure(read.Error());
    if (!changed) {
        WarnFailure(Result<void>::Failure(changed.Error()), "list the members");
        return;
    }

    if (changed.Value()) {
        tree_->Refresh();
    }

    if (model_.Find(renameKey_) == nullptr) {
        // 이름을 고치기 전에 되돌린 멤버다.
        renameKey_ = NoSoundGraphMemberKey;
    }

    NotifySelection();
}

uint64 SoundGraphMembersView::SelectedKey() const noexcept {
    const Optional<uint64> selected = tree_ ? tree_->SelectedKey() : Optional<uint64>();
    return selected && model_.Find(*selected) != nullptr ? *selected : NoSoundGraphMemberKey;
}

void SoundGraphMembersView::OnTreeSelectionChanged(ui::SelectionCause cause) noexcept {
    if (!syncing_) {
        NotifySelection();
    }

    // 다시 채움이 없어진 줄을 뺀 것은 사용자가 고른 것이 아니다.
    if (syncing_ || !started_ || cause == ui::SelectionCause::Direct ||
        SelectedKey() == NoSoundGraphMemberKey) {
        return;
    }

    syncing_ = true;
    args_.canvas->ClearSelection();
    syncing_ = false;
}

void SoundGraphMembersView::OnGraphSelectionChanged() noexcept {
    if (!syncing_ && started_ && !args_.canvas->Selection().IsEmpty()) {
        SelectSilently(NoSoundGraphMemberKey);
    }
}

void SoundGraphMembersView::SelectSilently(uint64 key) noexcept {
    const bool before = syncing_;
    syncing_ = true;
    tree_->ClearSelection();
    if (key != NoSoundGraphMemberKey) {
        RevealMember(key);
        WarnFailure(tree_->SetItemSelection(key, true), "select a member");
    }

    syncing_ = before;
    NotifySelection();
}

void SoundGraphMembersView::NotifySelection() const noexcept {
    if (started_ && onSelectionChanged_.IsBound()) {
        onSelectionChanged_.Execute();
    }
}

void SoundGraphMembersView::SelectMember(uint64 key) noexcept {
    if (!started_ || model_.Find(key) == nullptr) {
        return;
    }

    SelectSilently(key);
    syncing_ = true;
    args_.canvas->ClearSelection();
    syncing_ = false;
}

void SoundGraphMembersView::RevealMember(uint64 key) noexcept {
    const soundgraph::SoundGraphMember* member = model_.Find(key);
    if (member == nullptr) {
        return;
    }

    auto revealed = tree_->SetExpanded(SoundGraphMembersModel::SectionKey(member->kind), true);
    if (revealed) {
        auto index = tree_->FindIndex(key);
        revealed = index ? tree_->ScrollIndexIntoView(index.Value())
                         : Result<void>::Failure(index.Error());
    }

    WarnFailure(revealed, "show a member");
}

SoundGraphMemberRow* SoundGraphMembersView::RowFor(uint64 key) const noexcept {
    for (usize at = 0; tree_ && at < tree_->ChildCount(); ++at) {
        auto* row = ui::ElementCast<SoundGraphMemberRow>(tree_->ChildAt(at));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 SoundGraphMembersView::RowKeyAt(Vec2 window) const noexcept {
    for (usize at = 0; tree_ && at < tree_->ChildCount(); ++at) {
        ui::Element* child = tree_->ChildAt(at);
        if (!child->GetGeometry().Contains(window)) {
            continue;
        }

        if (const auto* row = ui::ElementCast<SoundGraphMemberRow>(child)) {
            return row->Key();
        }

        if (const auto* section = ui::ElementCast<SoundGraphMembersSectionRow>(child)) {
            return section->Key();
        }
    }

    return NoSoundGraphMemberKey;
}

uint32 SoundGraphMembersView::CommandUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

void SoundGraphMembersView::ToggleSection(uint64 key) noexcept {
    WarnFailure(tree_->SetExpanded(key, !tree_->IsExpanded(key)), "expand a section");
}

void SoundGraphMembersView::BeginRename(uint64 key, uint32 user) noexcept {
    if (!CanEdit() || model_.Find(key) == nullptr) {
        return;
    }

    // 메뉴가 닫혀 초점이 돌아온 뒤, 새 줄이 생긴 뒤에 연다.
    RevealMember(key);
    renameKey_ = key;
    renameUser_ = user;
    renameFrames_ = 0;
}

void SoundGraphMembersView::ShowNodes(Span<const SoundGraphMemberNode> nodes) noexcept {
    if (!started_ || nodes.IsEmpty()) {
        return;
    }

    Guid graph = nodes[0].graph;
    for (const SoundGraphMemberNode& node : nodes) {
        if (node.graph == args_.canvas->Graph()) {
            graph = node.graph;
            break;
        }
    }

    Array<Guid> shown(allocator_);
    for (const SoundGraphMemberNode& node : nodes) {
        if (!(node.graph == graph)) {
            continue;
        }

        if (auto added = shown.TryPushBack(node.node); !added) {
            WarnFailure(added, "show the nodes of a member");
            return;
        }
    }

    // 고른 멤버는 그대로 둔다.
    syncing_ = true;
    (void)args_.canvas->ShowNodes(graph, shown.View());
    syncing_ = false;
}

void SoundGraphMembersView::ShowMember(uint64 key) noexcept {
    ShowNodes(model_.NodesOf(key));
}

Vec2 SoundGraphMembersView::ComputeDesiredSize(float) const noexcept {
    return tree_ ? tree_->GetDesiredSize() : Vec2{};
}

Result<void> SoundGraphMembersView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!tree_) {
        return Result<void>::Success();
    }

    auto arranged =
        tree_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged) {
        // 문맥 메뉴는 여는 지점을 OpenAt이 준다. 원점에 크기 0으로 둔다.
        arranged = menu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
