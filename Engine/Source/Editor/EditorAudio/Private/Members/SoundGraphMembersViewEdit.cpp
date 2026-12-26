#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorAudioLog.h"
#include "SoundGraphMemberNameText.h"
#include "SoundGraphMembersView.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Members 탭의 편집 부분이다: 멤버 만들기·이름·지우기·복사, 명령과 단축키, 문맥 메뉴.
namespace rocks::editor {

namespace {

using soundgraph::SoundGraphMemberKind;
using soundgraph::SoundGraphMemberNameReject;
using soundgraph::SoundGraphMemberNode;

constexpr TextLiteral AddTitle = Loc("SoundGraphEditor.Members.Edit.Add", "Add Member");
constexpr TextLiteral RenameTitle = Loc("SoundGraphEditor.Members.Edit.Rename", "Rename Member");
constexpr TextLiteral DeleteTitle = Loc("SoundGraphEditor.Members.Edit.Delete", "Delete Member");
constexpr TextLiteral CutTitle = Loc("SoundGraphEditor.Members.Edit.Cut", "Cut Member");
constexpr TextLiteral DuplicateTitle =
    Loc("SoundGraphEditor.Members.Edit.Duplicate", "Duplicate Member");
constexpr TextLiteral DeleteUnusedText =
    Loc("SoundGraphEditor.Members.DeleteUnused", "Delete Unused Members");
constexpr TextLiteral DeleteUnusedToolTip =
    Loc("SoundGraphEditor.Members.DeleteUnusedToolTip",
        "Deletes the members of this section that are not connected to anything.");
constexpr TextLiteral ShowNodesText =
    Loc("SoundGraphEditor.Members.ShowNodes", "Jump to Node(s) in Graph");
constexpr TextLiteral ShowNodesToolTip =
    Loc("SoundGraphEditor.Members.ShowNodesToolTip",
        "Selects the nodes of this member and shows them in the graph.");

constexpr TextLiteral UnreadableNamesText =
    Loc("SoundGraphEditor.Members.UnreadableNames",
        "The names of this graph could not be read; see the log");

// 새 노드와 이미 있는 노드 사이의 거리다.
constexpr float SpotGap = 32.0f;
// 아직 재지 않은 노드(새 노드 포함)의 크기로 보는 값이다.
constexpr Vec2 UnmeasuredNodeSize{200, 80};
// 보이는 자리가 꽉 찼을 때 한 번에 비키는 거리와 그 횟수다.
constexpr float SpotStep = 32.0f;
constexpr uint32 MaxSpotSteps = 64;

bool IsUnused(Span<const SoundGraphMemberNode> nodes) noexcept {
    for (const SoundGraphMemberNode& node : nodes) {
        if (node.connected) {
            return false;
        }
    }

    return true;
}

bool HasNodeNear(const nodegraph::GraphLayout& graph, Vec2 point) noexcept {
    for (const nodegraph::NodeLayout& node : graph.nodes) {
        if (math::Abs(node.position.x - point.x) < SpotStep &&
            math::Abs(node.position.y - point.y) < SpotStep) {
            return true;
        }
    }

    return false;
}

// spot에 새 노드를 두면 겹치는(사이가 SpotGap보다 좁은) 노드의 아래 변이다. 없으면 빈 값이다.
Optional<float> BlockedUntil(const GraphCanvas& canvas, const nodegraph::GraphLayout& graph,
                             Vec2 spot) noexcept {
    for (const nodegraph::NodeLayout& node : graph.nodes) {
        const GraphNodeElement* element = canvas.FindNodeElement(node.node);
        Vec2 size = element != nullptr ? element->Layout().size : Vec2{};
        if (size.x <= 0.0f || size.y <= 0.0f) {
            size = UnmeasuredNodeSize;
        }

        if (spot.x < node.position.x + size.x + SpotGap &&
            node.position.x < spot.x + UnmeasuredNodeSize.x + SpotGap &&
            spot.y < node.position.y + size.y + SpotGap &&
            node.position.y < spot.y + UnmeasuredNodeSize.y + SpotGap) {
            return node.position.y + size.y;
        }
    }

    return {};
}

// start부터 아래로, 다음에는 오른쪽 열로 가며 노드와 겹치지 않는 자리를 찾는다. 새 노드가 end
// 안에 들어가는 자리가 없으면 빈 값이다.
Optional<Vec2> FreeSpot(const GraphCanvas& canvas, const nodegraph::GraphLayout& graph, Vec2 start,
                        Vec2 end) noexcept {
    for (float x = start.x; x + UnmeasuredNodeSize.x <= end.x;
         x += UnmeasuredNodeSize.x + SpotGap) {
        // 막는 노드의 아래로만 가므로 끝난다.
        for (float y = start.y; y + UnmeasuredNodeSize.y <= end.y;) {
            const Optional<float> bottom = BlockedUntil(canvas, graph, {x, y});
            if (!bottom) {
                return Vec2{x, y};
            }

            y = *bottom + SpotGap;
        }
    }

    return {};
}

} // namespace

SoundGraphEditTarget SoundGraphMembersView::EditTarget() const noexcept {
    return {.packages = args_.packages,
            .nodes = args_.nodes,
            .model = args_.model,
            .patch = args_.patch};
}

bool SoundGraphMembersView::Edit(StringView action, const Text& title,
                                 SoundGraphEditBuilder&& build) noexcept {
    if (!CanEdit() || !EditSoundGraph(EditTarget(), allocator_, action, title, Move(build))) {
        return false;
    }

    Rebuild();
    return true;
}

Vec2 SoundGraphMembersView::ViewCenter() const noexcept {
    const Vec2 size = args_.canvas->GetGeometry().size;
    return args_.canvas->View().PanelToGraph({size.x * 0.5f, size.y * 0.5f});
}

soundgraph::SoundGraphMemberSpot
SoundGraphMembersView::CenterSpot(const nodegraph::GraphDocumentLayout& layout) const noexcept {
    soundgraph::SoundGraphMemberSpot spot{
        .graph = args_.canvas->Graph(), .position = ViewCenter(), .layout = nullptr, .pin = {}};
    const Vec2 end = args_.canvas->View().PanelToGraph(args_.canvas->GetGeometry().size);
    for (const nodegraph::GraphLayout& graph : layout.graphs) {
        if (graph.graph != spot.graph) {
            continue;
        }

        if (const Optional<Vec2> free = FreeSpot(*args_.canvas, graph, spot.position, end)) {
            spot.position = *free;
            break;
        }

        for (uint32 step = 0; step < MaxSpotSteps && HasNodeNear(graph, spot.position); ++step) {
            spot.position = {spot.position.x + SpotStep, spot.position.y + SpotStep};
        }
    }

    return spot;
}

void SoundGraphMembersView::AddMember(SoundGraphMemberKind kind, uint32 user) noexcept {
    Guid node{};
    const bool added =
        Edit("add a member", Text(AddTitle),
             SoundGraphEditBuilder::CreateLambda(
                 [this, kind, &node](const SoundGraphEditing& edit) noexcept {
                     auto made = soundgraph::AddSoundGraphMember(
                         edit.context, kind, CenterSpot(edit.layout), edit.ids, edit.commands);
                     if (!made) {
                         return Result<void>::Failure(made.Error());
                     }

                     node = made.Value();
                     return Result<void>::Success();
                 }));
    if (added) {
        const uint64 key = model_.KeyOfNode(node);
        SelectMember(key);
        BeginRename(key, user);
    }
}

bool SoundGraphMembersView::VerifyName(uint64 key, StringView text, Text& error) noexcept {
    const soundgraph::SoundGraphMember* member = model_.Find(key);
    if (!started_ || member == nullptr) {
        // 사라진 멤버의 편집은 CommitName이 버린다.
        return true;
    }

    SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
    const auto checked = ReadSoundGraph(
        EditTarget(), allocator_,
        SoundGraphReader::CreateLambda(
            [this, key, text, member,
             &reject](const soundgraph::SoundGraphMemberEditContext& context) noexcept {
                auto judged = soundgraph::CheckSoundGraphMemberName(context, member->kind,
                                                                    model_.NodesOf(key), text);
                reject = judged ? judged.Value() : SoundGraphMemberNameReject::None;
                return judged ? Result<void>::Success() : Result<void>::Failure(judged.Error());
            }));
    if (!checked) {
        Log::Warning(LogEditorAudio,
                     "The names of the sound graph {Asset} could not be read "
                     "({Error})",
                     args_.asset, ErrorCodeName(checked.Error()));
        error = Text(UnreadableNamesText);
        return false;
    }

    if (reject == SoundGraphMemberNameReject::None) {
        return true;
    }

    error = SoundGraphMemberNameRejectText(reject);
    return false;
}

void SoundGraphMembersView::CommitName(uint64 key, StringView text) noexcept {
    RebuildIfPending();
    const Span<const SoundGraphMemberNode> nodes = model_.NodesOf(key);
    if (nodes.IsEmpty()) {
        return;
    }

    const bool renamed = Edit(
        "rename a member", Text(RenameTitle),
        SoundGraphEditBuilder::CreateLambda([nodes, text](const SoundGraphEditing& edit) noexcept {
            SoundGraphMemberNameReject reject = SoundGraphMemberNameReject::None;
            return soundgraph::RenameSoundGraphMember(edit.context, nodes, text, edit.commands,
                                                      reject);
        }));
    if (renamed) {
        // 이름 순서대로 다시 놓인 줄이 보이게 한다.
        RevealMember(key);
    }
}

void SoundGraphMembersView::RenameMemberOf(Guid node, uint32 user) noexcept {
    if (!started_) {
        return;
    }

    RebuildIfPending();
    BeginRename(model_.KeyOfNode(node), user);
}

void SoundGraphMembersView::RenameSelected() noexcept {
    BeginRename(SelectedKey(), CommandUser());
}

void SoundGraphMembersView::DuplicateSelected() noexcept {
    RebuildIfPending();
    const Span<const SoundGraphMemberNode> nodes = model_.NodesOf(SelectedKey());
    if (nodes.IsEmpty()) {
        return;
    }

    const SoundGraphMemberNode source = nodes[0];
    Guid node{};
    const bool added =
        Edit("duplicate a member", Text(DuplicateTitle),
             SoundGraphEditBuilder::CreateLambda(
                 [this, &source, &node](const SoundGraphEditing& edit) noexcept {
                     auto made = soundgraph::DuplicateSoundGraphMember(
                         edit.context, source, CenterSpot(edit.layout), edit.ids, edit.commands);
                     if (!made) {
                         return Result<void>::Failure(made.Error());
                     }

                     node = made.Value();
                     return Result<void>::Success();
                 }));
    if (added) {
        SelectMember(model_.KeyOfNode(node));
    }
}

bool SoundGraphMembersView::CopySelected() noexcept {
    const Span<const SoundGraphMemberNode> nodes = model_.NodesOf(SelectedKey());
    return !nodes.IsEmpty() && args_.canvas->CopyNode(nodes[0].graph, nodes[0].node);
}

bool SoundGraphMembersView::RemoveSelected(StringView action, const Text& title) noexcept {
    RebuildIfPending();
    const uint64 key = SelectedKey();
    const Span<const SoundGraphMemberNode> nodes = model_.NodesOf(key);
    if (nodes.IsEmpty()) {
        return false;
    }

    const uint64 beside = model_.KeyBeside(key);
    const bool removed = Edit(
        action, title,
        SoundGraphEditBuilder::CreateLambda([nodes](const SoundGraphEditing& edit) noexcept {
            return soundgraph::RemoveSoundGraphMember(nodes, edit.context.allocator, edit.commands);
        }));
    if (removed) {
        SelectMember(beside);
    }

    return removed;
}

void SoundGraphMembersView::DeleteSelected() noexcept {
    (void)RemoveSelected("delete a member", Text(DeleteTitle));
}

void SoundGraphMembersView::CutSelected() noexcept {
    // 복사하지 못한 멤버는 지우지 않는다.
    if (CanEdit() && CopySelected()) {
        (void)RemoveSelected("cut a member", Text(CutTitle));
    }
}

void SoundGraphMembersView::PasteMembers() noexcept {
    if (CanEdit()) {
        (void)args_.canvas->PasteClipboardAt(ViewCenter());
    }
}

void SoundGraphMembersView::RebuildIfPending() noexcept {
    if (rebuildPending_) {
        Rebuild();
    }
}

bool SoundGraphMembersView::HasUnused(SoundGraphMemberKind kind) const noexcept {
    for (uint32 at = 0; at < model_.Count(kind); ++at) {
        if (IsUnused(model_.NodesOf(model_.KeyAt(kind, at)))) {
            return true;
        }
    }

    return false;
}

void SoundGraphMembersView::RemoveUnused(SoundGraphMemberKind kind) noexcept {
    if (!started_) {
        return;
    }

    // 같은 프레임에 이어진 멤버를 지우지 않는다.
    RebuildIfPending();
    (void)Edit(
        "delete the unused members", Text(DeleteUnusedText),
        SoundGraphEditBuilder::CreateLambda([this, kind](const SoundGraphEditing& edit) noexcept {
            for (uint32 at = 0; at < model_.Count(kind); ++at) {
                const auto nodes = model_.NodesOf(model_.KeyAt(kind, at));
                if (!IsUnused(nodes)) {
                    continue;
                }

                if (auto removed = soundgraph::RemoveSoundGraphMember(nodes, edit.context.allocator,
                                                                      edit.commands);
                    !removed) {
                    return removed;
                }
            }

            return Result<void>::Success();
        }));
}

Result<void> SoundGraphMembersView::BuildCommands() noexcept {
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *args_.generic,
                                                    *args_.bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    struct Row {
        Guid id;
        void (SoundGraphMembersView::*run)() noexcept;
    };
    constexpr Row EditRows[] = {
        {GenericRenameCommand, &SoundGraphMembersView::RenameSelected},
        {GenericDeleteCommand, &SoundGraphMembersView::DeleteSelected},
        {GenericDuplicateCommand, &SoundGraphMembersView::DuplicateSelected},
        {GenericCutCommand, &SoundGraphMembersView::CutSelected}};
    for (const Row& row : EditRows) {
        const auto run = row.run;
        if (auto mapped = list.Value()->Map(
                row.id, {.execute = Delegate<void()>::CreateLambda(
                             [this, run]() noexcept { (this->*run)(); }),
                         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
                             return CanEdit() && SelectedKey() != NoSoundGraphMemberKey;
                         })});
            !mapped) {
            return mapped;
        }
    }

    // 복사는 읽기 전용이어도 된다.
    if (auto mapped = list.Value()->Map(
            GenericCopyCommand,
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { (void)CopySelected(); }),
             .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
                 return started_ && SelectedKey() != NoSoundGraphMemberKey;
             })});
        !mapped) {
        return mapped;
    }

    if (auto mapped = list.Value()->Map(
            GenericPasteCommand,
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { PasteMembers(); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [this]() noexcept { return CanEdit() && args_.canvas->CanPasteClipboard(); })});
        !mapped) {
        return mapped;
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> SoundGraphMembersView::MakeMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), menu_.Get());
    const ui::CommandList& commands = *commands_;
    if (model_.Find(menuKey_) != nullptr) {
        menu.AddCommand(GenericRenameCommand, commands);
        menu.AddEntry(Text(ShowNodesText), {.execute = Delegate<void()>::CreateLambda(
                                                [this]() noexcept { ShowMember(SelectedKey()); }),
                                            .toolTip = Text(ShowNodesToolTip)});
        menu.AddSeparator();
        menu.AddCommand(GenericCutCommand, commands);
        menu.AddCommand(GenericCopyCommand, commands);
        menu.AddCommand(GenericPasteCommand, commands);
        menu.AddCommand(GenericDuplicateCommand, commands);
        menu.AddCommand(GenericDeleteCommand, commands);
    } else {
        menu.AddCommand(GenericPasteCommand, commands);
        if (const auto section = SoundGraphMembersModel::SectionOf(menuKey_)) {
            const SoundGraphMemberKind kind = *section;
            menu.AddEntry(Text(DeleteUnusedText),
                          {.execute = Delegate<void()>::CreateLambda(
                               [this, kind]() noexcept { RemoveUnused(kind); }),
                           .canExecute = Delegate<bool()>::CreateLambda(
                               [this, kind]() noexcept { return CanEdit() && HasUnused(kind); }),
                           .toolTip = Text(DeleteUnusedToolTip)});
        }
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

ui::KeyReply SoundGraphMembersView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (started_ && key.input.type == input::InputEventType::KeyDown &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply SoundGraphMembersView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!started_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    ui::AffineTransform2D inverse;
    if (event.type == ui::PointerEventType::Up && GetGeometry().render.TryInverse(inverse)) {
        menuKey_ = RowKeyAt(event.position);
        SelectMember(menuKey_);
        if (auto opened =
                menu_->OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer);
            !opened) {
            Log::Warning(LogEditorAudio,
                         "The sound graph members menu could not be opened ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
