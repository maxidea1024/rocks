#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMemberNameCell.h"

#include "../../Blend/AnimationBlendCells.h"
#include "../../EditorAnimationLog.h"
#include "AnimationGraphMembersView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_member_name_cell {

void WarnFailure(const Result<void>& done) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The name of a member could not be shown ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

// 칸 하나다. 칸의 처리기가 쥔다.
struct NameCell {
    explicit NameCell(Allocator& allocator) noexcept : seen(allocator) {
    }

    uint64 Key(const AnimationGraphMembersView& view) const noexcept {
        return target.node == Guid{} ? target.key : view.Model().KeyOfNode(target.node);
    }

    // 칸의 글이 마지막으로 보인 이름에서 달라졌는지다.
    bool IsEdited(StringView text) const noexcept {
        return text != seen.View();
    }

    // 멤버의 지금 이름을 보인다. isForced가 아니면 고치는 중인 글은 덮지 않는다.
    void Show(bool isForced) noexcept {
        const SharedPtr<ui::EditableTextBox> shown = box.Lock();
        const SharedPtr<AnimationGraphMembersView> view = members.Lock();
        const AnimationGraphMember* const member = view ? view->Model().Find(Key(*view)) : nullptr;
        if (!shown) {
            return;
        }

        ui::EditableText& editor = shown->Editor();
        editor.SetReadOnly(member == nullptr || !view->CanEdit());
        if (member == nullptr) {
            return;
        }

        const StringView name = member->name.View();
        const bool keepsText = !isForced && editor.IsFocused() && IsEdited(editor.GetText());
        WarnFailure(seen.TryAssign(name));
        if (!keepsText) {
            WarnFailure(editor.SetText(name));
            WarnFailure(shown->SetError(Text()));
        }

        // 고치는 중이어도 Esc는 지금 이름으로 돌아간다.
        editor.SetRevertText(name);
    }

    // 받는 이름인지다. 아니면 까닭을 보인다.
    bool Verify(StringView text) const noexcept {
        const SharedPtr<ui::EditableTextBox> shown = box.Lock();
        const SharedPtr<AnimationGraphMembersView> view = members.Lock();
        if (!shown || !view) {
            return false;
        }

        Text problem;
        const bool isValid = view->VerifyName(Key(*view), text, problem);
        WarnFailure(shown->SetError(problem));
        return isValid;
    }

    void Commit(StringView text, ui::TextCommitReason reason) noexcept {
        // 글 칸은 고치지 않았어도 초점을 잃으면 확정한다. 그 사이 이름이 밖에서 바뀌었으면 옛
        // 이름을 되쓰게 된다.
        const bool isEdited = reason == ui::TextCommitReason::Enter || IsEdited(text);
        if (reason != ui::TextCommitReason::Cleared && isEdited) {
            if (Verify(text)) {
                if (const SharedPtr<AnimationGraphMembersView> view = members.Lock()) {
                    view->CommitName(Key(*view), text);
                }
            } else if (reason == ui::TextCommitReason::Enter) {
                // 고쳐 쓸 수 있게 친 글과 까닭을 남긴다. Esc는 이름으로 돌아간다.
                if (const SharedPtr<ui::EditableTextBox> shown = box.Lock()) {
                    shown->Editor().SetRevertText(seen.View());
                }

                return;
            }
        }

        // 물음을 기다리는 동안에는 앞 이름을 보인다.
        Show(true);
    }

    WeakPtr<ui::EditableTextBox> box;
    WeakPtr<AnimationGraphMembersView> members;
    AnimationMemberNameTarget target{};
    // 마지막으로 보인 멤버의 이름이다.
    String seen;
};

} // namespace animation_graph_member_name_cell

Result<SharedPtr<ui::Element>>
MakeAnimationMemberNameCell(Allocator& allocator, const InspectorRowUi& ui,
                            AnimationBlendCells& cells,
                            const SharedPtr<AnimationGraphMembersView>& members,
                            const AnimationMemberNameTarget& target) noexcept {
    using animation_graph_member_name_cell::NameCell;
    using Made = Result<SharedPtr<ui::Element>>;
    auto cell = SharedPtr<NameCell>::TryMake(allocator, allocator);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, ui.shaper, ui.platform,
                                                       false);
    if (!cell || !box) {
        return Made::Failure(!cell ? cell.Error() : box.Error());
    }

    if (auto ready = box.Value()->Initialize({}, ui.fontSize); !ready) {
        return Made::Failure(ready.Error());
    }

    cell.Value()->box = box.Value();
    cell.Value()->members = members;
    cell.Value()->target = target;
    // cell은 cells만 쥔다. cells를 비우면 남은 칸은 아무 일도 하지 않는다.
    const WeakPtr<NameCell> weak = cell.Value();
    ui::EditableText& editor = box.Value()->Editor();
    editor.SetRevertTextOnEscape(true);
    editor.SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([weak](StringView text) noexcept {
            const SharedPtr<NameCell> self = weak.Lock();
            const SharedPtr<ui::EditableTextBox> shown =
                self ? self->box.Lock() : SharedPtr<ui::EditableTextBox>();
            // 우리가 넣은 글은 볼 것이 없다.
            if (shown && shown->Editor().IsFocused()) {
                (void)self->Verify(text);
            }
        }));
    editor.SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
        [weak](StringView text, ui::TextCommitReason reason) noexcept {
            if (const SharedPtr<NameCell> self = weak.Lock()) {
                self->Commit(text, reason);
            }
        }));
    const SharedPtr<ui::Element> element(box.Value());
    auto followed = cells.Follow(
        element,
        Delegate<void()>::CreateLambda([self = cell.Value()]() noexcept { self->Show(false); }));
    return followed ? Made::Success(element) : Made::Failure(followed.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
