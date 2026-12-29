#pragma once

#include "../Private/Graph/Members/AnimationGraphMemberChange.h"
#include "../Private/Graph/Members/AnimationGraphMemberDragOperation.h"
#include "../Private/Graph/Members/AnimationGraphMemberRow.h"
#include "../Private/Graph/Members/AnimationGraphMembersView.h"
#include "AnimationGraphEditorTestBench.h"

#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>

// Members 탭의 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 24.7절).
namespace rocks::editor::animation_graph_editor_test_support {

// 줄을 다시 채우고, 배치하고, 이름 칸을 여는 데 드는 프레임 수다.
inline constexpr int32 MemberSettleFrames = 3;
// 노드가 없는 그래프 자리다.
inline constexpr Vec2 EmptySpot{4000, 4000};

struct MembersBench : GraphEditorBench {
    // 새 그래프의 창을 열고 메모리 클립보드를 쓰게 한다.
    bool OpenMembers(StringView path = GraphPath) noexcept {
        return ready && (registered || Register()) && OpenNew(path) && Attach();
    }

    bool Attach() noexcept {
        registered = true;
        GraphCanvasClipboard clipboard = Canvas().Clipboard();
        clipboard.platform = {.readClipboardText = &TestClipboard::Read,
                              .writeClipboardText = &TestClipboard::Write};
        Canvas().SetClipboard(clipboard);
        Members().SetQuestionHook(AnimationGraphMembersView::QuestionHook::CreateLambda(
            [this](AnimationGraphQuestionKind kind, const Text& shown,
                   AnimationGraphQuestion::Answer&& reply) noexcept {
                CHECK(kind == AnimationGraphQuestionKind::Confirm);
                ++questions;
                question = shown.Clone();
                answer = Move(reply);
            }));
        return Settle();
    }

    bool Settle() noexcept {
        for (int32 frame = 0; frame < MemberSettleFrames; ++frame) {
            if (!Frame()) {
                return false;
            }
        }

        return true;
    }

    AnimationGraphMembersView& Members() const noexcept {
        return *graphWindow->Members();
    }

    const AnimationGraphMembersModel& Model() const noexcept {
        return Members().Model();
    }

    usize Count(AnimationGraphMemberKind kind) const noexcept {
        usize count = 0;
        for (const AnimationGraphMember& member : Model().Members()) {
            count += member.kind == kind ? 1 : 0;
        }

        return count;
    }

    // 이름이 name인 첫 멤버다. 없으면 NoAnimationGraphMemberKey다.
    uint64 KeyOf(AnimationGraphMemberKind kind, StringView name) const noexcept {
        for (const AnimationGraphMember& member : Model().Members()) {
            if (member.kind == kind && member.name.View() == name) {
                return member.key;
            }
        }

        return NoAnimationGraphMemberKey;
    }

    uint64 KeyOfParameter(StringView name) const noexcept {
        return KeyOf(AnimationGraphMemberKind::Parameter, name);
    }

    StringView NameOf(uint64 key) const noexcept {
        const AnimationGraphMember* const member = Model().Find(key);
        return member != nullptr ? member->name.View() : StringView();
    }

    // 에셋의 파라미터 이름이 차례까지 expected와 같은지다. 인자가 없으면 파라미터가 없는지다.
    template <class... Names>
    bool HasParameters(const Names&... expected) noexcept {
        // 끝의 빈 글은 인자가 없을 때 빈 배열이 되지 않게 한다.
        const StringView names[] = {StringView(expected)..., StringView()};
        return MatchParameters(Span<const StringView>(names, sizeof...(Names)));
    }

    bool MatchParameters(Span<const StringView> expected) noexcept {
        bool same = false;
        const bool read = ReadGraph([&](const AnimationGraph& graph) noexcept {
            same = graph.parameters.Size() == expected.Size();
            for (usize index = 0; same && index < expected.Size(); ++index) {
                auto name = assets.env.names.Acquire(graph.parameters[index].name);
                same = name && name.Value().View() == expected[index];
            }
        });
        return read && same;
    }

    // 새로 만든 멤버의 이름 칸을 닫고 name으로 확정한다. 열린 칸이 없으면 거짓이다.
    bool NameNew(uint64 key, StringView name) noexcept {
        if (!Settle()) {
            return false;
        }

        AnimationGraphMemberRow* const row = Members().RowFor(key);
        if (row == nullptr || !row->Label()->IsInEditMode()) {
            return false;
        }

        row->Label()->CancelEditMode();
        Members().CommitName(key, name);
        return Settle() && NameOf(key) == name;
    }

    // name인 Float 파라미터를 고른 파라미터의 뒤에 넣는다.
    uint64 AddParameter(StringView name) noexcept {
        Members().AddParameter(0);
        const uint64 key = Members().SelectedKey();
        return NameNew(key, name) ? key : NoAnimationGraphMemberKey;
    }

    uint64 AddInputPose(StringView name) noexcept {
        Members().AddInputPose(0);
        const uint64 key = Members().SelectedKey();
        return NameNew(key, name) ? key : NoAnimationGraphMemberKey;
    }

    // 상태 기계를 메뉴로 넣고 그 그래프의 줄을 준다.
    uint64 AddMachine(Vec2 at) noexcept {
        if (!AddFromMenu("State Machine", at) || !Settle()) {
            return NoAnimationGraphMemberKey;
        }

        const Guid node = FindNode(AnimationStateMachineNodeKey);
        for (const AnimationGraphMember& member : Model().Members()) {
            if (member.kind == AnimationGraphMemberKind::Graph && member.place.node == node) {
                return member.key;
            }
        }

        return NoAnimationGraphMemberKey;
    }

    bool SendKey(input::Key key, bool control = false) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        chord.control = control;
        return Members().SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() && Settle();
    }

    // 이 창의 모델이다. 늘 GraphSessionModel이다.
    SharedPtr<GraphSessionModel> SessionModel() noexcept {
        const SharedPtr<GraphViewModel>& shown = Canvas().Model();
        return SharedPtr<GraphSessionModel>(shown, static_cast<GraphSessionModel*>(shown.Get()));
    }

    // 화면의 규칙을 거치지 않고 편집 하나를 넣는다. 이름이 겹치는 파라미터처럼 화면으로는 만들 수
    // 없는 문서를 만든다.
    Result<void> Apply(AnimationGraphMemberChange& change) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        const AnimationGraphMemberTarget target{.packages = &assets.Packages(),
                                                .nodes = &registration.Nodes().Documents(),
                                                .edits = &edits,
                                                .graphs = &graphCommands,
                                                .model = SessionModel(),
                                                .object = object.Value()};
        return ApplyAnimationGraphMemberChange(target, change, Invariant("Test Edit"));
    }

    // index에 name인 파라미터를 넣는 편집이다.
    AnimationGraphMemberChange InsertChange(usize index, StringView name) noexcept {
        AnimationGraphMemberChange change(screen.allocator);
        change.parameter.kind = AnimationParameterChange::Kind::Insert;
        change.parameter.index = index;
        auto interned = assets.env.names.TryIntern(name);
        CHECK(interned);
        change.parameter.value.name = interned ? interned.Value() : Name{};
        return change;
    }

    // 떠 있는 물음에 답한다.
    bool Reply(ui::AppReturnType value) noexcept {
        const AnimationGraphQuestion::Answer reply = Move(answer);
        answer = {};
        const bool asked = reply.IsBound();
        reply.ExecuteIfBound(value);
        return asked && Settle();
    }

    bool Undo() noexcept {
        return Canvas().Model()->Undo().IsSuccess() && Settle();
    }

    bool Redo() noexcept {
        return Canvas().Model()->Redo().IsSuccess() && Settle();
    }

    usize UndoCount() const noexcept {
        return editing.History().UndoCount();
    }

    // name을 읽는 노드의 수다. 모든 그래프를 본다.
    usize ReaderCount(StringView name) noexcept {
        Array<AnimationGraphMemberNode> readers(screen.allocator);
        auto read = Canvas().Model()->Read();
        CHECK(read && CollectAnimationParameterReaders(read.Value().Document(),
                                                       registration.Nodes().Documents().Catalog(),
                                                       name, screen.allocator, readers));
        return readers.Size();
    }

    SharedPtr<AnimationGraphMemberDragOperation> Drag(uint64 key, AssetId from) noexcept {
        auto made = SharedPtr<AnimationGraphMemberDragOperation>::TryMake(
            screen.allocator, screen.MakeShaper(), from, key);
        return made ? made.Value() : SharedPtr<AnimationGraphMemberDragOperation>();
    }

    // 캔버스의 그래프 점을 가리키는 끌기 사건이다.
    ui::DragEvent EventAt(const SharedPtr<AnimationGraphMemberDragOperation>& drag,
                          Vec2 point) noexcept {
        const Vec2 panel = Canvas().View().GraphToPanel(point);
        return {.pointer = {ui::PointerEventType::Move, Canvas().GetGeometry().render.Apply(panel)},
                .modifiers = {},
                .operation = drag};
    }

    // 파라미터를 그래프 점에 놓는다.
    bool Drop(uint64 key, Vec2 point) noexcept {
        const auto drag = Drag(key, graphAsset);
        if (!drag) {
            return false;
        }

        const ui::DragEvent event = EventAt(drag, point);
        return Canvas().OnDragOver(event) == ui::DragOverReply::Accept && Canvas().OnDrop(event) &&
               Settle();
    }

    int32 questions = 0;
    Text question;
    AnimationGraphQuestion::Answer answer;
    bool registered = false;
};

} // namespace rocks::editor::animation_graph_editor_test_support
