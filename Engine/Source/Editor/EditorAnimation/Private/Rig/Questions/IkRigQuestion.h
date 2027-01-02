#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class CustomDialog;
struct CustomDialogButton;
class EditableTextBox;
class Element;
class TextComboBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 묻는 창의 단추 차례다. 창을 그냥 닫으면 음수다.
inline constexpr int32 IkRigAddSolverButton = 0;
inline constexpr int32 IkRigAssignGoalButton = 0;
inline constexpr int32 IkRigAddChainButton = 0;
inline constexpr int32 IkRigAddChainWithGoalButton = 1;

// 새 사슬을 묻는 창에 보일 글이다.
struct IkRigChainQuestion {
    // 고칠 수 있는 이름의 초안이다.
    StringView name{};
    Text startBone{};
    Text endBone{};
    // 끝 본에 놓인 목표다. 없으면 비운다. 그때는 목표를 새로 만들지 묻는다.
    Text goal{};
    // 목표를 새로 만들 수 있는지다. 끝 본이 없으면 거짓이다.
    bool canAddGoal = false;
};

// IK Rig 창이 새 목표와 새 사슬을 만들기 전에 묻는 창이다(Docs/Design/IkRig 6.10절 — UE
// FIKRigEditorController의 물음 셋). 한 번에 하나만 연다. 놓거나 Cancel하면 답 없이 닫는다. UI
// 스레드 전용이다.
//
// 사용 예:
//   auto asked = question.AskSolver(*docks, types, Answer::CreateLambda([this](int32 button)
//       noexcept { if (button == IkRigAddSolverButton) { Add(question.PickedSolver()); } }));
class IkRigQuestion final {
public:
    // 단추의 차례다. 이 안에서 다음 물음을 열어도 된다.
    using Answer = Delegate<void(int32 button)>;

    explicit IkRigQuestion(Allocator& allocator) noexcept;
    ~IkRigQuestion() noexcept;

    IkRigQuestion(const IkRigQuestion&) = delete;
    IkRigQuestion& operator=(const IkRigQuestion&) = delete;

    // 묻기 전에 한 번 부른다. 오류: shaper가 null InvalidArgument.
    Result<void> Start(const SharedPtr<ui::TextShaper>& shaper,
                       const ui::Platform& platform) noexcept;

    // from이 붙은 창 위에 모달로 연다. 오류: Start 전 NotReady, 이미 열려 있음 Busy, 창을 만들거나
    // 열지 못함. 오류면 answer는 불리지 않는다.
    //
    // 처음 솔버다: 종류 콤보(전신 솔버가 처음 값), Add Solver, Skip.
    Result<void> AskSolver(const ui::Element& from, TypeRegistry& types, Answer&& answer) noexcept;
    // 새 목표를 있는 사슬에 적을지다: Assign Goal, Skip Goal.
    Result<void> AskAssignGoal(const ui::Element& from, const Text& goal, const Text& chain,
                               Answer&& answer) noexcept;
    // 새 사슬이다: Add Chain, Add Chain and Goal(목표가 있으면 Add Chain using Goal), Cancel.
    Result<void> AskChain(const ui::Element& from, const IkRigChainQuestion& chain,
                          Answer&& answer) noexcept;

    bool IsOpen() const noexcept;
    void Cancel() noexcept;

    // 마지막 물음의 답이다. 다음 물음까지 남는다. 사슬의 이름은 양끝 공백을 뺀 것이다.
    TypeId PickedSolver() const noexcept;
    StringView ChainName() const noexcept;

    // 시험이 보는 부품이다. 열지 않았거나 그 창에 없으면 null이다.
    ui::CustomDialog* Dialog() const noexcept;
    ui::TextComboBox* SolverBox() const noexcept;
    ui::EditableTextBox* NameBox() const noexcept;

private:
    // 열린 창 하나다. 닫힘은 이것을 약하게 가리키므로 객체가 먼저 사라져도 된다.
    struct Pending;

    Result<void> Open(const ui::Element& from, const Text& title,
                      const SharedPtr<ui::Element>& content, Span<ui::CustomDialogButton> buttons,
                      Answer&& answer) noexcept;
    Result<SharedPtr<ui::EditableTextBox>> MakeBox(StringView text, bool isReadOnly) noexcept;
    // 사슬의 이름이 비면 더하는 단추를 끈다.
    void HandleNameChanged(StringView name) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_{};
    SharedPtr<Pending> pending_;
    SharedPtr<ui::TextComboBox> solver_;
    SharedPtr<ui::EditableTextBox> name_;
    Array<TypeId> types_;
    bool canAddGoal_ = false;
};

} // namespace rocks::editor
