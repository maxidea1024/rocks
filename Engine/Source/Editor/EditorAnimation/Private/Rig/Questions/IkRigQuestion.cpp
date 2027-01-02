#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigQuestion.h"

#include "../../EditorAnimationLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <EditorFramework/ClassPicker/ClassChoice.h>
#include <EditorFramework/ClassPicker/ClassChoices.h>
#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_question {

constexpr TextLiteral SolverTitle = Loc("IkRigEditor.Question.SolverTitle", "Add Default Solver");
constexpr TextLiteral AddSolverText = Loc("IkRigEditor.Question.AddSolver", "Add Solver");
constexpr TextLiteral SkipText = Loc("IkRigEditor.Question.Skip", "Skip");
constexpr TextLiteral AssignTitle =
    Loc("IkRigEditor.Question.AssignTitle", "Assign Existing Goal to Retarget Chain");
constexpr TextLiteral AssignMessage =
    Loc("IkRigEditor.Question.Assign", "Assign goal, {Goal} to retarget chain, {Chain}?");
constexpr TextLiteral AssignGoalText = Loc("IkRigEditor.Question.AssignGoal", "Assign Goal");
constexpr TextLiteral SkipGoalText = Loc("IkRigEditor.Question.SkipGoal", "Skip Goal");
constexpr TextLiteral ChainTitle = Loc("IkRigEditor.Question.ChainTitle", "Add New Retarget Chain");
constexpr TextLiteral ChainNameText = Loc("IkRigEditor.Question.ChainName", "Chain Name");
constexpr TextLiteral StartBoneText = Loc("IkRigEditor.Question.StartBone", "Start Bone");
constexpr TextLiteral EndBoneText = Loc("IkRigEditor.Question.EndBone", "End Bone");
constexpr TextLiteral GoalText = Loc("IkRigEditor.Question.Goal", "Goal");
constexpr TextLiteral AddChainText = Loc("IkRigEditor.Question.AddChain", "Add Chain");
constexpr TextLiteral AddChainAndGoalText =
    Loc("IkRigEditor.Question.AddChainAndGoal", "Add Chain and Goal");
constexpr TextLiteral AddChainUsingGoalText =
    Loc("IkRigEditor.Question.AddChainUsingGoal", "Add Chain using Goal");

// UE가 적은 크기다: 콤보와 이름 칸의 최소 폭, 줄의 여백.
constexpr float MinimumFieldWidth = 200.0f;
constexpr float MaximumFieldWidth = 4096.0f;
constexpr Vec4 RowPadding{2.0f, 1.0f, 2.0f, 1.0f};

void WarnQuestion(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The IK rig question could not {Action} ({Error})", action,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace ik_rig_question

struct IkRigQuestion::Pending {
    SharedPtr<ui::CustomDialog> dialog;
    Answer answer;
};

IkRigQuestion::IkRigQuestion(Allocator& allocator) noexcept
    : allocator_(allocator), types_(allocator) {
}

IkRigQuestion::~IkRigQuestion() noexcept {
    Cancel();
    if (name_) {
        name_->Editor().SetOnTextChanged({});
    }
}

Result<void> IkRigQuestion::Start(const SharedPtr<ui::TextShaper>& shaper,
                                  const ui::Platform& platform) noexcept {
    if (!shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = shaper;
    platform_ = platform;
    return Result<void>::Success();
}

bool IkRigQuestion::IsOpen() const noexcept {
    return Dialog() != nullptr && Dialog()->IsOpen();
}

void IkRigQuestion::Cancel() noexcept {
    // 닫는 동안 오는 통지가 이 객체로 돌아오지 않게 먼저 뗀다.
    const SharedPtr<Pending> closing = Move(pending_);
    pending_.Reset();
    if (!closing) {
        return;
    }

    closing->answer = {};
    const SharedPtr<ui::CustomDialog> dialog = Move(closing->dialog);
    if (dialog && dialog->IsOpen()) {
        // 닫지 못한 까닭은 대화상자가 남긴다.
        (void)dialog->Close();
    }
}

Result<void> IkRigQuestion::Open(const ui::Element& from, const Text& title,
                                 const SharedPtr<ui::Element>& content,
                                 Span<ui::CustomDialogButton> buttons, Answer&& answer) noexcept {
    auto pending = SharedPtr<Pending>::TryMake(allocator_);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!pending || !dialog) {
        return Result<void>::Failure(!pending ? pending.Error() : dialog.Error());
    }

    Result<void> ready = dialog.Value()->Initialize(
        {.title = title.Clone(), .content = content, .buttons = buttons, .useScrollBox = false});
    const WeakPtr<Pending> weak(pending.Value());
    ready = ready
                ? dialog.Value()->Show(from, ui::CustomDialog::ClosedCallback::CreateLambda(
                                                 [weak](int32 button) noexcept {
                                                     const SharedPtr<Pending> closed = weak.Lock();
                                                     if (!closed) {
                                                         return;
                                                     }

                                                     // 답이 다음 물음을 열 수 있으므로 비운 뒤
                                                     // 부른다.
                                                     Answer reply = Move(closed->answer);
                                                     closed->answer = {};
                                                     closed->dialog.Reset();
                                                     reply.ExecuteIfBound(button);
                                                 }))
                : Move(ready);
    if (ready) {
        pending.Value()->dialog = Move(dialog.Value());
        pending.Value()->answer = Move(answer);
        pending_ = Move(pending.Value());
    }

    return ready;
}

// ---- 물음 ----

Result<void> IkRigQuestion::AskSolver(const ui::Element& from, TypeRegistry& types,
                                      Answer&& answer) noexcept {
    using namespace ik_rig_question;
    if (!shaper_ || IsOpen()) {
        return Result<void>::Failure(!shaper_ ? ErrorCode::NotReady : ErrorCode::Busy);
    }

    Array<ClassChoice> choices(allocator_);
    Result<void> ready = CollectClassChoices(types, ObjectTypeIdOf<IkSolverDefinition>(),
                                             ClassChoiceFilter(), choices);
    types_.Clear();
    Array<StringView> options(allocator_);
    int32 selected = choices.IsEmpty() ? -1 : 0;
    for (const ClassChoice& choice : choices) {
        if (choice.type == ObjectTypeIdOf<FullBodyIkSolverDefinition>()) {
            selected = static_cast<int32>(types_.Size());
        }

        ready = ready ? options.TryPushBack(choice.name.SourcePattern()) : Move(ready);
        ready = ready ? types_.TryPushBack(choice.type) : Move(ready);
    }

    if (!ready) {
        return ready;
    }

    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto size = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!combo || !size) {
        return Result<void>::Failure(!combo ? combo.Error() : size.Error());
    }

    ready = combo.Value()->Initialize({.options = options.View(), .selected = selected});
    ready = ready ? size.Value()->SetSizeRange({MinimumFieldWidth, 0.0f},
                                               {MaximumFieldWidth, MaximumFieldWidth})
                  : Move(ready);
    ready = ready ? size.Value()->TryAddChild(combo.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    solver_ = Move(combo.Value());
    ui::CustomDialogButton buttons[] = {
        {.text = Text(AddSolverText), .role = ui::CustomDialogButtonRole::Confirm, .primary = true},
        {.text = Text(SkipText)}};
    return Open(from, Text(SolverTitle), SharedPtr<ui::Element>(size.Value()), buttons,
                Move(answer));
}

Result<void> IkRigQuestion::AskAssignGoal(const ui::Element& from, const Text& goal,
                                          const Text& chain, Answer&& answer) noexcept {
    using namespace ik_rig_question;
    if (!shaper_ || IsOpen()) {
        return Result<void>::Failure(!shaper_ ? ErrorCode::NotReady : ErrorCode::Busy);
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_,
                                    AssignMessage.Format({{"Goal", goal}, {"Chain", chain}}),
                                    ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = Text(AssignGoalText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(SkipGoalText), .role = ui::CustomDialogButtonRole::Cancel}};
    return Open(from, Text(AssignTitle), SharedPtr<ui::Element>(label.Value()), buttons,
                Move(answer));
}

Result<SharedPtr<ui::EditableTextBox>> IkRigQuestion::MakeBox(StringView text,
                                                              bool isReadOnly) noexcept {
    auto box =
        SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!box) {
        return box;
    }

    if (auto ready = box.Value()->Initialize(text, ui::NormalFontSize); !ready) {
        return Result<SharedPtr<ui::EditableTextBox>>::Failure(ready.Error());
    }

    box.Value()->Editor().SetReadOnly(isReadOnly);
    return box;
}

Result<void> IkRigQuestion::AskChain(const ui::Element& from, const IkRigChainQuestion& chain,
                                     Answer&& answer) noexcept {
    using namespace ik_rig_question;
    if (!shaper_ || IsOpen()) {
        return Result<void>::Failure(!shaper_ ? ErrorCode::NotReady : ErrorCode::Busy);
    }

    auto grid = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    auto size = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto name = MakeBox(chain.name, false);
    if (!grid || !size || !name) {
        return Result<void>::Failure(!grid ? grid.Error() : !size ? size.Error() : name.Error());
    }

    struct Row {
        TextLiteral label;
        StringView text;
    };
    const Row rows[] = {{ChainNameText, {}},
                        {StartBoneText, chain.startBone.SourcePattern()},
                        {EndBoneText, chain.endBone.SourcePattern()},
                        {GoalText, chain.goal.SourcePattern()}};
    // 이름과 칸은 같은 폭이다.
    Result<void> ready = grid.Value()->SetColumnFill(0, 1.0f);
    ready = ready ? grid.Value()->SetColumnFill(1, 1.0f) : Move(ready);
    uint32 line = 0;
    for (const Row& row : rows) {
        auto label = ui::MakePlainLabel(allocator_, shaper_, Text(row.label), ui::NormalFontSize);
        SharedPtr<ui::EditableTextBox> field = name.Value();
        if (line > 0) {
            auto box = MakeBox(row.text, true);
            ready = ready && !box ? Result<void>::Failure(box.Error()) : Move(ready);
            field = box ? Move(box.Value()) : SharedPtr<ui::EditableTextBox>();
        }

        ready = ready && !label ? Result<void>::Failure(label.Error()) : Move(ready);
        if (!ready) {
            return ready;
        }

        ready = grid.Value()->TryAddSlot(label.Value(), {.column = 0,
                                                         .row = line,
                                                         .padding = RowPadding,
                                                         .horizontal = ui::StackAlignment::Start,
                                                         .vertical = ui::StackAlignment::Center});
        ready = ready ? grid.Value()->TryAddSlot(field, {.column = 1,
                                                         .row = line,
                                                         .padding = RowPadding,
                                                         .vertical = ui::StackAlignment::Center})
                      : Move(ready);
        ++line;
    }

    // 두 칸이 같은 폭이고 오른쪽이 이름 칸의 최소 폭이다.
    ready = ready ? size.Value()->SetSizeRange(
                        {(MinimumFieldWidth + RowPadding.x + RowPadding.z) * 2.0f, 0.0f},
                        {MaximumFieldWidth, MaximumFieldWidth})
                  : Move(ready);
    ready = ready ? size.Value()->TryAddChild(grid.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    name_ = Move(name.Value());
    name_->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateRaw(this, &IkRigQuestion::HandleNameChanged));
    const bool hasGoal = !chain.goal.IsEmpty();
    canAddGoal_ = hasGoal || chain.canAddGoal;
    const bool hasName = !ChainName().IsEmpty();
    ui::CustomDialogButton buttons[] = {
        {.text = Text(AddChainText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true,
         .enabled = hasName},
        {.text = Text(hasGoal ? AddChainUsingGoalText : AddChainAndGoalText),
         .enabled = hasName && canAddGoal_},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    return Open(from, Text(ChainTitle), SharedPtr<ui::Element>(size.Value()), buttons,
                Move(answer));
}

void IkRigQuestion::HandleNameChanged(StringView name) noexcept {
    if (!IsOpen()) {
        return;
    }

    const bool hasName = !name.TrimAscii().IsEmpty();
    ui::CustomDialog& dialog = *Dialog();
    ik_rig_question::WarnQuestion(
        dialog.SetButtonEnabled(static_cast<usize>(IkRigAddChainButton), hasName),
        "update its buttons");
    ik_rig_question::WarnQuestion(
        dialog.SetButtonEnabled(static_cast<usize>(IkRigAddChainWithGoalButton),
                                hasName && canAddGoal_),
        "update its buttons");
}

// ---- 답 ----

TypeId IkRigQuestion::PickedSolver() const noexcept {
    const int32 index = solver_ ? solver_->SelectedIndex() : -1;
    return index >= 0 && static_cast<usize>(index) < types_.Size()
               ? types_[static_cast<usize>(index)]
               : TypeId{};
}

StringView IkRigQuestion::ChainName() const noexcept {
    return name_ ? name_->Editor().GetText().TrimAscii() : StringView();
}

ui::CustomDialog* IkRigQuestion::Dialog() const noexcept {
    return pending_ ? pending_->dialog.Get() : nullptr;
}

ui::TextComboBox* IkRigQuestion::SolverBox() const noexcept {
    return solver_.Get();
}

ui::EditableTextBox* IkRigQuestion::NameBox() const noexcept {
    return name_.Get();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
