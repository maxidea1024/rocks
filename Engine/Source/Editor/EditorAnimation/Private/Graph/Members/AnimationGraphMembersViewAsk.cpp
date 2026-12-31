#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorAnimationLog.h"
#include "../AnimationGraphSignatures.h"
#include "AnimationGraphCallers.h"
#include "AnimationGraphMembersView.h"

#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>

// Members 탭의 묻는 부분이다: 이 그래프를 부르는 그래프나 읽는 노드가 있으면 이름이나 타입을
// 바꾸거나 지우기 전에 묻는다.
namespace rocks::editor {

namespace animation_graph_members_ask {

constexpr TextLiteral DeleteTitle =
    Loc("AnimationGraphEditor.Members.Edit.Delete", "Delete Member");
constexpr TextLiteral CutTitle = Loc("AnimationGraphEditor.Members.Edit.Cut", "Cut Member");

constexpr TextLiteral ReadersText =
    Loc("AnimationGraphEditor.Members.Ask.Readers",
        "{Count, plural, one {# node in this graph reads} other {# nodes in this graph read}} "
        "{Name}. Without it, the graph has errors.");
constexpr TextLiteral ReadersUnknownText = Loc("AnimationGraphEditor.Members.Ask.ReadersUnknown",
                                               "The nodes that read {Name} could not be counted.");
constexpr TextLiteral CallersText =
    Loc("AnimationGraphEditor.Members.Ask.Callers",
        "{Count, plural, one {# other animation graph uses} other {# other animation graphs use}} "
        "this graph. Connections and values that they set for {Name} will be lost.");
constexpr TextLiteral CallersUnknownText =
    Loc("AnimationGraphEditor.Members.Ask.CallersUnknown",
        "The animation graphs that use this graph could not be found. Connections and values that "
        "they set for {Name} will be lost.");
constexpr TextLiteral BothText =
    Loc("AnimationGraphEditor.Members.Ask.Both", "{First}\n\n{Second}");
constexpr TextLiteral DeleteQuestionText =
    Loc("AnimationGraphEditor.Members.Ask.Delete", "{Reasons}\n\nDelete {Name}?");
constexpr TextLiteral RenameQuestionText =
    Loc("AnimationGraphEditor.Members.Ask.Rename", "{Reasons}\n\nRename {Name} to {NewName}?");

constexpr TextLiteral RetypeQuestionText =
    Loc("AnimationGraphEditor.Members.Ask.ChangeType", "{Reasons}\n\nChange the type of {Name}?");
constexpr TextLiteral LostConnectionsText =
    Loc("AnimationGraphEditor.Members.Ask.LostConnections",
        "{Count, plural, one {# connection} other {# connections}} from the nodes that read {Name} "
        "will be removed.");

// 까닭 하나를 더한다.
void AddReason(Text& reasons, Text&& reason) noexcept {
    reasons = reasons.IsEmpty()
                  ? Move(reason)
                  : Text::Format(BothText, {{"First", Move(reasons)}, {"Second", Move(reason)}});
}

} // namespace animation_graph_members_ask

void AnimationGraphMembersView::SetQuestionHook(QuestionHook&& hook) noexcept {
    hook_ = Move(hook);
}

void AnimationGraphMembersView::SyncFresh() noexcept {
    const EditorPackageInfo* const package = args_.packages->Find(args_.asset);
    const uint64 saves = package != nullptr ? package->saves : 0;
    const uint64 signature = args_.signatures->RevisionOf(args_.asset);
    if (saves != freshSaves_ || signature != freshSignature_) {
        fresh_.Clear();
        freshSaves_ = saves;
        freshSignature_ = signature;
    }
}

void AnimationGraphMembersView::MarkFresh(uint64 key) noexcept {
    SyncFresh();
    // 적용한 상태가 없으면(화면 갱신이 꺼진 실행) 고친 것이 다른 그래프에 바로 보인다.
    if (freshSignature_ == 0 || key == NoAnimationGraphMemberKey) {
        return;
    }

    if (auto marked = fresh_.Add(key); !marked) {
        // 기록하지 못하면 한 번 더 물을 뿐이다.
        Log::Warning(LogEditorAnimation,
                     "A new member of the animation graph {Asset} could not be tracked ({Error})",
                     args_.asset, ErrorCodeName(marked.Error()));
    }
}

bool AnimationGraphMembersView::IsFresh(uint64 key) noexcept {
    SyncFresh();
    return fresh_.Contains(key);
}

Text AnimationGraphMembersView::RetypeReason(const AnimationGraphMember& member,
                                             AnimationValueType type) noexcept {
    using namespace animation_graph_members_ask;
    uint32 lost = 0;
    nodegraph::GraphCommandList unused(allocator_);
    const auto read = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            auto built = BuildAnimationParameterTypeChange(members.context, members.layout,
                                                           member.index, type, unused);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            lost = built.Value();
            return Result<void>::Success();
        });
    if (!read) {
        // 묻지 않아도 된다. 바꾸는 편집이 같은 까닭으로 실패하고 알린다.
        Log::Warning(LogEditorAnimation,
                     "The nodes that read '{Name}' in the animation graph {Asset} could not be "
                     "checked ({Error})",
                     member.name.View(), args_.asset, ErrorCodeName(read.Error()));
    }

    return lost != 0
               ? Text::Format(LostConnectionsText, {{"Count", static_cast<int64>(lost)},
                                                    {"Name", DisplayName(member.name.View())}})
               : Text();
}

Text AnimationGraphMembersView::QuestionFor(RequestKind kind, const AnimationGraphMember& member,
                                            StringView name, AnimationValueType type) noexcept {
    using namespace animation_graph_members_ask;
    const bool isParameter = member.kind == AnimationGraphMemberKind::Parameter;
    const bool isRename = kind == RequestKind::Rename;
    const bool isRetype = kind == RequestKind::Retype;
    Text reasons = isRetype ? RetypeReason(member, type) : Text();
    // 이름을 바꾸면 읽는 노드도 함께 바뀐다. 이름이 비었거나 겹치면 읽는 노드가 이것을 잃는지 알 수
    // 없다.
    if (isParameter && !isRename && !isRetype && !member.name.IsEmpty()) {
        usize readers = 0;
        const auto read = ReadAnimationGraphMembers(
            Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
                const Span<const AnimationGraphParameter> parameters = members.context.parameters;
                usize same = 0;
                for (const AnimationGraphParameter& parameter : parameters) {
                    same += parameter.name == parameters[member.index].name ? 1 : 0;
                }

                if (same > 1) {
                    return Result<void>::Success();
                }

                Array<AnimationGraphMemberNode> found(allocator_);
                auto collected = CollectAnimationParameterReaders(
                    members.context.document, members.context.catalog, member.name.View(),
                    allocator_, found);
                readers = found.Size();
                return collected;
            });
        if (!read) {
            Log::Warning(LogEditorAnimation,
                         "The nodes that read '{Name}' in the animation graph {Asset} could not be "
                         "counted ({Error})",
                         member.name.View(), args_.asset, ErrorCodeName(read.Error()));
            AddReason(reasons, Text::Format(ReadersUnknownText,
                                            {{"Name", DisplayName(member.name.View())}}));
        } else if (readers != 0) {
            AddReason(reasons,
                      Text::Format(ReadersText, {{"Count", static_cast<int64>(readers)},
                                                 {"Name", DisplayName(member.name.View())}}));
        }
    }

    // 파라미터와 입력 pose는 부르는 노드의 핀이다. 대소문자만 바꾸면 핀이 그대로다.
    const bool isPin = isParameter || member.kind == AnimationGraphMemberKind::InputPose;
    const bool keepsPin = isRename && NameTextEquals(member.name.View(), name);
    if (isPin && !keepsPin && !member.name.IsEmpty() && !IsFresh(member.key)) {
        const Optional<usize> callers =
            CountAnimationGraphCallers(*args_.packages, args_.asset, allocator_);
        if (!callers) {
            AddReason(reasons, Text::Format(CallersUnknownText,
                                            {{"Name", DisplayName(member.name.View())}}));
        } else if (*callers != 0) {
            AddReason(reasons,
                      Text::Format(CallersText, {{"Count", static_cast<int64>(*callers)},
                                                 {"Name", DisplayName(member.name.View())}}));
        }
    }

    if (reasons.IsEmpty()) {
        return Text();
    }

    if (isRetype) {
        return Text::Format(RetypeQuestionText, {{"Reasons", Move(reasons)},
                                                 {"Name", DisplayName(member.name.View())}});
    }

    return isRename ? Text::Format(RenameQuestionText, {{"Reasons", Move(reasons)},
                                                        {"Name", DisplayName(member.name.View())},
                                                        {"NewName", DisplayName(name)}})
                    : Text::Format(DeleteQuestionText, {{"Reasons", Move(reasons)},
                                                        {"Name", DisplayName(member.name.View())}});
}

void AnimationGraphMembersView::RequestEdit(RequestKind kind, uint64 key, StringView name,
                                            AnimationValueType type) noexcept {
    SyncRows();
    const AnimationGraphMember* const member = model_.Find(key);
    // 물음은 하나씩이다. 떠 있는 동안에는 새로 받지 않는다.
    if (!CanEdit() || member == nullptr || request_.kind != RequestKind::None) {
        return;
    }

    Text question = QuestionFor(kind, *member, name, type);
    if (question.IsEmpty()) {
        Perform(kind, key, name, type);
        return;
    }

    if (auto kept = request_.name.TryAssign(name); !kept) {
        NotifyFailed(kept.Error());
        return;
    }

    // 이름 칸이 닫히는 도중일 수 있다. 다음 Update에 묻는다.
    request_.kind = kind;
    request_.key = key;
    request_.type = type;
    request_.question = Move(question);
    request_.waits = true;
}

void AnimationGraphMembersView::Perform(RequestKind kind, uint64 key, StringView name,
                                        AnimationValueType type) noexcept {
    using namespace animation_graph_members_ask;
    switch (kind) {
    case RequestKind::None:
        break;
    case RequestKind::Rename:
        Rename(key, name);
        break;
    case RequestKind::Delete:
        Remove(key, DeleteTitle);
        break;
    case RequestKind::Cut:
        // 복사하지 못한 멤버는 지우지 않는다.
        if (Copy(key)) {
            Remove(key, CutTitle);
        }
        break;
    case RequestKind::Retype:
        Retype(key, type);
        break;
    }
}

void AnimationGraphMembersView::AskPending() noexcept {
    if (!request_.waits) {
        return;
    }

    request_.waits = false;
    const Text question = Move(request_.question);
    auto answered =
        AnimationGraphQuestion::Answer::CreateRaw(this, &AnimationGraphMembersView::OnAnswer);
    if (hook_.IsBound()) {
        hook_.Execute(AnimationGraphQuestionKind::Confirm, question, Move(answered));
        return;
    }

    // 물음은 Stop이 먼저 닫으므로 답이 이 객체보다 오래 살지 않는다.
    if (auto opened = question_.Open(*this, shaper_, AnimationGraphQuestionKind::Confirm,
                                     question.Clone(), Move(answered));
        !opened) {
        Log::Error(LogEditorAnimation,
                   "The question about a member of the animation graph {Asset} could not be shown "
                   "({Error})",
                   args_.asset, ErrorCodeName(opened.Error()));
        request_.kind = RequestKind::None;
        NotifyFailed(opened.Error());
    }
}

void AnimationGraphMembersView::OnAnswer(ui::AppReturnType answer) noexcept {
    const RequestKind kind = request_.kind;
    request_.kind = RequestKind::None;
    if (!started_ || kind == RequestKind::None || answer != ui::AppReturnType::Yes) {
        return;
    }

    // 묻는 동안 문서가 바뀌었을 수 있다. 멤버를 다시 찾고 이름을 다시 검사한다.
    const String name = Move(request_.name);
    SyncRows();
    Perform(kind, request_.key, name.View(), request_.type);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
