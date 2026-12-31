#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorAnimationLog.h"
#include "AnimationGraphMembersView.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <AnimationGraphTools/AnimationParameterText.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphFreeSpot.h>
#include <GraphView/GraphNavigator.h>
#include <GraphView/GraphNodeNameText.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiFramework/Application/Application.h>

// Members 탭의 편집 부분이다: 만들기, 이름, 지우기, 복사와 붙여넣기, 찾아가기.
namespace rocks::editor {

namespace animation_graph_members_edit {

using Kind = AnimationGraphMemberKind;
using ParameterMade = Result<AnimationGraphParameter>;

constexpr TextLiteral AddParameterTitle =
    Loc("AnimationGraphEditor.Members.Edit.AddParameter", "Add Parameter");
constexpr TextLiteral AddInputPoseTitle =
    Loc("AnimationGraphEditor.Members.Edit.AddInputPose", "Add Input Pose");
constexpr TextLiteral RenameTitle =
    Loc("AnimationGraphEditor.Members.Edit.Rename", "Rename Member");
constexpr TextLiteral DuplicateTitle =
    Loc("AnimationGraphEditor.Members.Edit.Duplicate", "Duplicate Parameter");
constexpr TextLiteral RetypeTitle =
    Loc("AnimationGraphEditor.Members.Edit.ChangeType", "Change Parameter Type");
constexpr TextLiteral PasteTitle =
    Loc("AnimationGraphEditor.Members.Edit.Paste", "Paste Parameter");

constexpr TextLiteral EditFailedText =
    Loc("AnimationGraphEditor.Members.EditFailed", "The graph was not changed");
constexpr TextLiteral TooManyParametersText = Loc("AnimationGraphEditor.Members.TooManyParameters",
                                                  "A graph can have up to {Count} parameters");
constexpr TextLiteral SharedNameTakenText =
    Loc("AnimationGraphEditor.Members.SharedNameTaken",
        "Another parameter or input pose already uses this name.");
constexpr TextLiteral UnreadableNamesText =
    Loc("AnimationGraphEditor.Members.UnreadableNames",
        "The names of this graph could not be read. See the Output Log for details.");
constexpr TextLiteral NotRenamedText =
    Loc("AnimationGraphEditor.Members.NotRenamed", "{Name} was not renamed");
constexpr TextLiteral NotCopiedText =
    Loc("AnimationGraphEditor.Members.NotCopied", "{Name} could not be copied");
constexpr TextLiteral InvalidParameterText =
    Loc("AnimationGraphEditor.Members.InvalidParameter", "Its name or default value is not valid.");
constexpr TextLiteral NoReadersText =
    Loc("AnimationGraphEditor.Members.NoReferences", "No node in this graph reads {Name}");

// 겹치지 않는 이름을 만들어 넣는다.
Result<Name> MakeName(const AnimationGraphMemberContext& context, StringView base) noexcept {
    StringBuilder<> name(context.allocator);
    if (auto made = MakeAnimationMemberName(context, base, name); !made) {
        return Result<Name>::Failure(made.Error());
    }

    return context.names.TryIntern(name.View());
}

} // namespace animation_graph_members_edit

AnimationGraphMemberTarget AnimationGraphMembersView::Target() const noexcept {
    return {.packages = args_.packages,
            .nodes = args_.nodes,
            .edits = args_.edits,
            .graphs = args_.graphs,
            .model = args_.model,
            .object = args_.object};
}

void AnimationGraphMembersView::Notify(Text&& text, Text&& detail) const noexcept {
    args_.notify.ExecuteIfBound(Move(text), Move(detail));
}

void AnimationGraphMembersView::NotifyFailed(ErrorCode error) const noexcept {
    Notify(Text(animation_graph_members_edit::EditFailedText),
           Text::FromValue(ErrorCodeName(error)));
}

bool AnimationGraphMembersView::Edit(const TextLiteral& title, const EditBuilder& build) noexcept {
    if (!CanEdit()) {
        return false;
    }

    AnimationGraphMemberChange change(allocator_);
    Result<void> done = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            return build.Execute(members, change);
        });
    if (!done) {
        Log::Warning(LogEditorAnimation,
                     "The edit '{Title}' of the animation graph {Asset} could not be prepared "
                     "({Error})",
                     title.Source(), args_.asset, ErrorCodeName(done.Error()));
    } else {
        done = ApplyAnimationGraphMemberChange(Target(), change, title);
    }

    if (!done) {
        NotifyFailed(done.Error());
        return false;
    }

    if (change.parameter.kind == AnimationParameterChange::Kind::Rename) {
        // 파라미터는 이름이 신원이다. 새 이름을 같은 줄로 잇는다.
        model_.FollowRename(model_.KeyOfParameter(change.parameter.index), change.parameter.name);
    }

    Rebuild();
    return true;
}

// ---- 만들기 ----

uint64 AnimationGraphMembersView::InsertParameter(const TextLiteral& title,
                                                  const ParameterMaker& make) noexcept {
    using namespace animation_graph_members_edit;
    SyncRows();
    const AnimationGraphMember* const selected = model_.Find(SelectedKey());
    const bool follows = selected != nullptr && selected->kind == Kind::Parameter;
    const usize after = follows ? selected->index + usize{1} : 0;
    usize index = 0;
    bool isFull = false;
    const bool added =
        Edit(title, EditBuilder::CreateLambda([&](const AnimationGraphMembersRead& members,
                                                  AnimationGraphMemberChange& change) noexcept {
                 const usize count = members.context.parameters.Size();
                 isFull = count >= AnimationMaxParameters;
                 if (isFull) {
                     return Result<void>::Success();
                 }

                 auto made = make.Execute(members);
                 if (!made) {
                     return Result<void>::Failure(made.Error());
                 }

                 index = follows ? after : count;
                 change.parameter.kind = AnimationParameterChange::Kind::Insert;
                 change.parameter.index = index;
                 change.parameter.value = Move(made.Value());
                 return Result<void>::Success();
             }));
    if (isFull) {
        Notify(Text::Format(TooManyParametersText,
                            {{"Count", static_cast<int64>(AnimationMaxParameters)}}));
    }

    if (!added || isFull) {
        return NoAnimationGraphMemberKey;
    }

    const uint64 key = model_.KeyOfParameter(index);
    MarkFresh(key);
    ShowNew(key);
    return key;
}

void AnimationGraphMembersView::AddParameter(uint32 user) noexcept {
    using namespace animation_graph_members_edit;
    const uint64 key = InsertParameter(
        AddParameterTitle,
        ParameterMaker::CreateLambda([](const AnimationGraphMembersRead& members) noexcept {
            auto name = MakeName(members.context, NewAnimationParameterName);
            if (!name) {
                return ParameterMade::Failure(name.Error());
            }

            AnimationGraphParameter made;
            made.name = name.Value();
            return ParameterMade::Success(Move(made));
        }));
    BeginRename(key, user);
}

void AnimationGraphMembersView::AddInputPose(uint32 user) noexcept {
    using namespace animation_graph_members_edit;
    SyncRows();
    nodegraph::GraphIdSource* const ids = started_ ? args_.model->Ids() : nullptr;
    if (!CanEdit() || ids == nullptr || model_.Members().IsEmpty()) {
        return;
    }

    // 입력 pose는 주 그래프에만 둘 수 있다. 주 그래프는 늘 첫 멤버다.
    const Guid graph = model_.Members()[0].graph;
    const SharedPtr<GraphCanvas> canvas = args_.reveal.Execute(graph);
    if (!canvas || (canvas->Graph() != graph && !args_.active->navigator->Open(graph))) {
        return;
    }

    Guid placed{};
    const bool added =
        Edit(AddInputPoseTitle,
             EditBuilder::CreateLambda([&](const AnimationGraphMembersRead& members,
                                           AnimationGraphMemberChange& change) noexcept {
                 AnimationGraphNewNode node(allocator_);
                 if (auto made = MakeAnimationInputPoseNode(members.context, node); !made) {
                     return made;
                 }

                 const nodegraph::GraphMenuQuery query{
                     .view = &members.view,
                     .layout = &members.layout,
                     .graph = graph,
                     .position = FindFreeNodeSpot(*canvas, members.layout),
                     .fromPins = {}};
                 auto built = nodegraph::BuildPlaceNodeCommands(
                     query, node.type, node.properties.View(), *ids, allocator_, change.commands);
                 if (!built) {
                     return Result<void>::Failure(built.Error());
                 }

                 placed = built.Value();
                 return Result<void>::Success();
             }));
    if (added) {
        const uint64 key = model_.KeyOfNode(placed);
        MarkFresh(key);
        ShowNew(key);
        BeginRename(key, user);
    }
}

void AnimationGraphMembersView::Duplicate(uint64 key) noexcept {
    using namespace animation_graph_members_edit;
    SyncRows();
    const AnimationGraphMember* const member = model_.Find(key);
    if (member == nullptr || member->kind != Kind::Parameter) {
        return;
    }

    const usize index = member->index;
    (void)InsertParameter(
        DuplicateTitle,
        ParameterMaker::CreateLambda([index](const AnimationGraphMembersRead& members) noexcept {
            const AnimationGraphMemberContext& context = members.context;
            const AnimationGraphParameter& source = context.parameters[index];
            // 이름이 규칙에 맞지 않는 파라미터도 복제한다. 그때는 새 파라미터의 이름을 쓴다.
            auto name = Result<Name>::Failure(ErrorCode::InvalidArgument);
            if (!source.name.IsNone()) {
                auto text = context.names.Acquire(source.name);
                name = text ? MakeName(context, text.Value().View())
                            : Result<Name>::Failure(text.Error());
            }

            if (!name && name.Error() == ErrorCode::InvalidArgument) {
                name = MakeName(context, NewAnimationParameterName);
            }

            if (!name) {
                return ParameterMade::Failure(name.Error());
            }

            AnimationGraphParameter made;
            made.name = name.Value();
            made.type = source.type;
            made.defaultValue = source.defaultValue;
            made.tooltip = source.tooltip.Clone();
            return ParameterMade::Success(Move(made));
        }));
}

// ---- 이름 ----

Result<nodegraph::NodeNameCheck>
AnimationGraphMembersView::BuildRename(const AnimationGraphMembersRead& members,
                                       const AnimationGraphMember& member, StringView text,
                                       AnimationGraphMemberChange& change) noexcept {
    const AnimationGraphMemberNode& place = member.place;
    switch (member.kind) {
    case AnimationGraphMemberKind::Graph:
    case AnimationGraphMemberKind::Layer:
        break;
    case AnimationGraphMemberKind::Parameter:
        return BuildAnimationParameterRename(members.context, member.index, text, change.commands);
    case AnimationGraphMemberKind::InputPose:
        return BuildAnimationInputPoseRename(members.context, place.graph, place.node, text,
                                             change.commands);
    }

    return nodegraph::BuildGraphNodeRename(members.view, place.graph, place.node, text,
                                           members.context.allocator, change.commands);
}

Text AnimationGraphMembersView::NameProblem(AnimationGraphMemberKind kind,
                                            const nodegraph::NodeNameCheck& check) noexcept {
    // 파라미터와 입력 pose는 이름을 함께 쓴다.
    const bool shares =
        kind == AnimationGraphMemberKind::Parameter || kind == AnimationGraphMemberKind::InputPose;
    return shares && check.issue == nodegraph::NodeNameIssue::Taken
               ? Text(animation_graph_members_edit::SharedNameTakenText)
               : NodeNameIssueText(check);
}

bool AnimationGraphMembersView::VerifyName(uint64 key, StringView text, Text& error) noexcept {
    const AnimationGraphMember* const member = model_.Find(key);
    if (!started_ || member == nullptr) {
        // 사라진 멤버의 편집은 CommitName이 버린다.
        return true;
    }

    AnimationGraphMemberChange unused(allocator_);
    nodegraph::NodeNameCheck check;
    const auto read = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            auto built = BuildRename(members, *member, text, unused);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            check = built.Value();
            return Result<void>::Success();
        });
    if (!read) {
        Log::Warning(LogEditorAnimation,
                     "The names of the animation graph {Asset} could not be read ({Error})",
                     args_.asset, ErrorCodeName(read.Error()));
        error = Text(animation_graph_members_edit::UnreadableNamesText);
        return false;
    }

    if (!check.IsValid()) {
        error = NameProblem(member->kind, check);
    }

    return check.IsValid();
}

void AnimationGraphMembersView::CommitName(uint64 key, StringView text) noexcept {
    SyncRows();
    const AnimationGraphMember* const member = model_.Find(key);
    // 앞뒤에 빈칸이 있는 이름도 고치지 않고 확정하면 그대로 둔다.
    if (!CanEdit() || member == nullptr || text == member->name.View() ||
        text.TrimAscii() == member->name.View()) {
        return;
    }

    RequestEdit(RequestKind::Rename, key, text.TrimAscii());
}

void AnimationGraphMembersView::Rename(uint64 key, StringView text) noexcept {
    using namespace animation_graph_members_edit;
    const AnimationGraphMember* const member = model_.Find(key);
    if (member == nullptr) {
        return;
    }

    const Kind kind = member->kind;
    Text oldName = DisplayName(member->name.View());
    nodegraph::NodeNameCheck check;
    const bool renamed =
        Edit(RenameTitle, EditBuilder::CreateLambda(
                              [member, text, &check](const AnimationGraphMembersRead& members,
                                                     AnimationGraphMemberChange& change) noexcept {
                                  auto built = BuildRename(members, *member, text, change);
                                  if (!built) {
                                      return Result<void>::Failure(built.Error());
                                  }

                                  // 묻는 동안 다른 멤버가 그 이름을 썼을 수 있다. 그러면 바꾸지
                                  // 않는다.
                                  check = built.Value();
                                  if (!check.IsValid() || member->kind != Kind::Parameter) {
                                      return Result<void>::Success();
                                  }

                                  auto name = members.context.names.TryIntern(text);
                                  if (!name) {
                                      return Result<void>::Failure(name.Error());
                                  }

                                  change.parameter.kind = AnimationParameterChange::Kind::Rename;
                                  change.parameter.index = member->index;
                                  change.parameter.name = name.Value();
                                  return Result<void>::Success();
                              }));
    if (!check.IsValid()) {
        Notify(Text::Format(NotRenamedText, {{"Name", Move(oldName)}}), NameProblem(kind, check));
    } else if (renamed) {
        // 이름의 차례대로 다시 놓인 줄이 보이게 한다. 다른 곳을 눌러 확정했을 수 있어 고른 것은
        // 바꾸지 않는다.
        if (!model_.IsShown(key)) {
            ClearSearch();
        }

        RevealMember(key);
    }
}

// ---- 타입 ----

void AnimationGraphMembersView::CommitType(uint64 key, AnimationValueType type) noexcept {
    SyncRows();
    const AnimationGraphMember* const member = model_.Find(key);
    if (member == nullptr || member->kind != AnimationGraphMemberKind::Parameter ||
        member->type == type) {
        return;
    }

    RequestEdit(RequestKind::Retype, key, {}, type);
}

void AnimationGraphMembersView::Retype(uint64 key, AnimationValueType type) noexcept {
    const AnimationGraphMember* const member = model_.Find(key);
    if (member == nullptr || member->kind != AnimationGraphMemberKind::Parameter) {
        return;
    }

    const usize index = member->index;
    (void)Edit(
        animation_graph_members_edit::RetypeTitle,
        EditBuilder::CreateLambda([index, type](const AnimationGraphMembersRead& members,
                                                AnimationGraphMemberChange& change) noexcept {
            change.parameter.kind = AnimationParameterChange::Kind::Retype;
            change.parameter.index = index;
            change.parameter.type = type;
            auto built = BuildAnimationParameterTypeChange(members.context, members.layout, index,
                                                           type, change.commands);
            return built ? Result<void>::Success() : Result<void>::Failure(built.Error());
        }));
}

// ---- 지우기와 클립보드 ----

void AnimationGraphMembersView::Remove(uint64 key, const TextLiteral& title) noexcept {
    const AnimationGraphMember* const member = model_.Find(key);
    if (member == nullptr) {
        return;
    }

    const uint64 beside = model_.KeyBeside(key);
    const bool removed = Edit(
        title, EditBuilder::CreateLambda([member](const AnimationGraphMembersRead&,
                                                  AnimationGraphMemberChange& change) noexcept {
            if (member->kind == AnimationGraphMemberKind::Parameter) {
                change.parameter.kind = AnimationParameterChange::Kind::Remove;
                change.parameter.index = member->index;
                return Result<void>::Success();
            }

            // 그래프면 주인 노드다. 안쪽 그래프도 함께 사라진다.
            return change.commands.RemoveNodes(member->place.graph,
                                               Span<const Guid>(&member->place.node, 1));
        }));
    if (removed) {
        SelectMember(beside);
    }
}

bool AnimationGraphMembersView::Copy(uint64 key) noexcept {
    using namespace animation_graph_members_edit;
    SyncRows();
    const AnimationGraphMember* const member = started_ ? model_.Find(key) : nullptr;
    if (member == nullptr || member->kind == Kind::Graph) {
        return false;
    }

    if (member->kind != Kind::Parameter) {
        return Canvas()->CopyNode(member->place.graph, member->place.node);
    }

    StringBuilder<> text(allocator_);
    Result<void> copied = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            return WriteAnimationParameterText(members.context.parameters[member->index],
                                               members.context.names, text);
        });
    const bool isInvalid = !copied && copied.Error() == ErrorCode::InvalidArgument;
    if (copied) {
        copied = ClipboardPlatform().writeClipboardText(text.View());
    }

    if (!copied) {
        Log::Warning(LogEditorAnimation,
                     "The parameter '{Name}' of the animation graph {Asset} could not be copied "
                     "({Error})",
                     member->name.View(), args_.asset, ErrorCodeName(copied.Error()));
        Notify(Text::Format(NotCopiedText, {{"Name", DisplayName(member->name.View())}}),
               isInvalid ? Text(InvalidParameterText)
                         : Text::FromValue(ErrorCodeName(copied.Error())));
    }

    return copied.IsOk();
}

bool AnimationGraphMembersView::ReadClip(String& out) const noexcept {
    return ClipboardPlatform().readClipboardText(out) &&
           IsAnimationParameterText(out.View(), allocator_);
}

bool AnimationGraphMembersView::CanPaste() const noexcept {
    String text(allocator_);
    return CanEdit() && (ReadClip(text) || Canvas()->CanPasteClipboard());
}

void AnimationGraphMembersView::Paste() noexcept {
    using namespace animation_graph_members_edit;
    if (!CanEdit()) {
        return;
    }

    String text(allocator_);
    if (!ReadClip(text)) {
        // 노드는 캔버스가 붙인다.
        const SharedPtr<GraphCanvas> canvas = Canvas();
        (void)canvas->PasteClipboardAt(GraphViewCenter(*canvas));
        return;
    }

    (void)InsertParameter(
        PasteTitle,
        ParameterMaker::CreateLambda([&text](const AnimationGraphMembersRead& members) noexcept {
            const AnimationGraphMemberContext& context = members.context;
            auto read = ReadAnimationParameterText(text.View(), context.names, context.allocator);
            if (!read) {
                return read;
            }

            auto base = context.names.Acquire(read.Value().name);
            auto name =
                base ? MakeName(context, base.Value().View()) : Result<Name>::Failure(base.Error());
            if (!name) {
                return ParameterMade::Failure(name.Error());
            }

            read.Value().name = name.Value();
            return read;
        }));
}

// ---- 찾아가기 ----

void AnimationGraphMembersView::ShowNode(const AnimationGraphMemberNode& place) noexcept {
    // 고른 멤버는 그대로 둔다.
    syncing_ = true;
    if (const SharedPtr<GraphCanvas> canvas = args_.reveal.Execute(place.graph)) {
        (void)canvas->ShowNodes(place.graph, Span<const Guid>(&place.node, 1));
    }

    syncing_ = false;
}

void AnimationGraphMembersView::Activate(uint64 key, uint32 user) noexcept {
    const AnimationGraphMember* const member = started_ ? model_.Find(key) : nullptr;
    if (member == nullptr) {
        return;
    }

    switch (member->kind) {
    case AnimationGraphMemberKind::Graph: {
        const ui::Application* const application = ui::Application::Find(*this);
        (void)args_.openGraph.Execute(member->graph,
                                      application != nullptr && application->IsShiftDown(user));
        break;
    }
    case AnimationGraphMemberKind::Parameter:
        BeginRename(key, user);
        break;
    case AnimationGraphMemberKind::InputPose:
    case AnimationGraphMemberKind::Layer:
        ShowNode(member->place);
        break;
    }
}

void AnimationGraphMembersView::FindReferences(uint64 key) noexcept {
    using namespace animation_graph_members_edit;
    SyncRows();
    const AnimationGraphMember* const member = started_ ? model_.Find(key) : nullptr;
    if (member == nullptr || member->kind != Kind::Parameter) {
        return;
    }

    Array<Guid> nodes(allocator_);
    const auto read = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            Array<AnimationGraphMemberNode> readers(allocator_);
            Result<void> collected =
                CollectAnimationParameterReaders(members.context.document, members.context.catalog,
                                                 member->name.View(), allocator_, readers);
            for (usize at = 0; collected && at < readers.Size(); ++at) {
                collected = nodes.TryPushBack(readers[at].node);
            }

            return collected;
        });
    if (!read) {
        Log::Warning(LogEditorAnimation,
                     "The nodes that read '{Name}' in the animation graph {Asset} could not be "
                     "found ({Error})",
                     member->name.View(), args_.asset, ErrorCodeName(read.Error()));
        return;
    }

    if (nodes.IsEmpty()) {
        Notify(Text::Format(NoReadersText, {{"Name", DisplayName(member->name.View())}}));
    } else {
        args_.showReferences.ExecuteIfBound(nodes.View());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
