#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigSolverRow.h"

#include "../IkRigSnapshot.h"
#include "IkRigSolverStack.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_solver_row {

constexpr TextLiteral RemoveToolTip =
    Loc("IkRigEditor.SolverStack.RemoveToolTip", "Delete solver and remove from stack.");

// UE SIKRigSolverStackItem의 손잡이 크기와 여백이다.
constexpr Vec2 HandleSize{18.0f, 18.0f};
constexpr float HandlePadding = 3.0f;
constexpr float PartPadding = 3.0f;
constexpr float DropLineThickness = 2.0f;

ui::Brush DropLineBrush() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

} // namespace ik_rig_solver_row

IkRigSolverRow::IkRigSolverRow(Allocator& allocator, IkRigSolverStack& stack) noexcept
    : ui::Element(allocator), allocator_(allocator), stack_(stack) {
}

IkRigSolverRow::~IkRigSolverRow() noexcept {
    if (enabled_) {
        enabled_->SetOnChanged({});
    }
}

// ---- 짓기 ----

Result<void> IkRigSolverRow::Initialize() noexcept {
    if (line_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Result<void> ready = BuildEnabledBox();
    ready = ready ? BuildLabels() : Move(ready);
    ready = ready ? BuildRemoveButton() : Move(ready);
    return ready ? BuildLine() : Move(ready);
}

Result<void> IkRigSolverRow::BuildEnabledBox() noexcept {
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    enabled_ = Move(box.Value());
    enabled_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
            stack_.SetSolverEnabled(solver_, state == ui::CheckState::Checked);
        }));
    return Result<void>::Success();
}

Result<void> IkRigSolverRow::BuildLabels() noexcept {
    auto title = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto problem = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!title || !problem) {
        return Result<void>::Failure(!title ? title.Error() : problem.Error());
    }

    title_ = Move(title.Value());
    problem_ = Move(problem.Value());
    problem_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    Result<void> ready = ui::EnableEllipsis(
        *title_, allocator_, stack_.Shaper(),
        ui::FontStyle{.typeface = ui::Typeface::Bold, .size = ui::NormalFontSize});
    return ready ? ui::EnableEllipsis(*problem_, allocator_, stack_.Shaper(), ui::NormalFontSize)
                 : Move(ready);
}

Result<void> IkRigSolverRow::BuildRemoveButton() noexcept {
    auto button = ui::MakeIconButton(
        allocator_, stack_.Shaper(), ui::icons::Delete, Text(ik_rig_solver_row::RemoveToolTip),
        Delegate<void()>::CreateLambda([this]() noexcept { stack_.RemoveSolver(solver_); }));
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    remove_ = Move(button.Value());
    return Result<void>::Success();
}

Result<void> IkRigSolverRow::BuildLine() noexcept {
    using namespace ik_rig_solver_row;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!line || !handle) {
        return Result<void>::Failure(!line ? line.Error() : handle.Error());
    }

    handle.Value()->SetDesiredSize(HandleSize);
    handle.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    const ui::StackSlot part{
        .before = PartPadding, .after = PartPadding, .alignment = ui::StackAlignment::Center};
    ui::StackSlot handleSlot = part;
    handleSlot.before = HandlePadding;
    handleSlot.after = HandlePadding;
    // 좁으면 잘못의 글부터 줄어든다.
    ui::StackSlot problemSlot = part;
    problemSlot.rule = ui::StackSizeRule::Fill;
    Result<void> ready = handle.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::DragHandle, HandleSize, ui::ThemeSlot::Foreground));
    ready = ready ? line.Value()->TryAddSlot(handle.Value(), handleSlot) : Move(ready);
    ready = ready ? line.Value()->TryAddSlot(enabled_, part) : Move(ready);
    ready = ready ? line.Value()->TryAddSlot(title_, part) : Move(ready);
    ready = ready ? line.Value()->TryAddSlot(problem_, problemSlot) : Move(ready);
    ready = ready ? line.Value()->TryAddSlot(remove_, part) : Move(ready);
    ready = ready ? TryAddChild(line.Value()) : Move(ready);
    if (ready) {
        line_ = Move(line.Value());
    }

    return ready;
}

// ---- 보이기 ----

Result<void> IkRigSolverRow::Bind(ui::TableItem item) noexcept {
    const IkRigSolverSnapshot* const solver = stack_.FindSolver(item.key);
    if (!line_ || solver == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    solver_ = solver->object;
    const Text problem = stack_.ProblemOf(*solver);
    const bool canEdit = stack_.CanEdit();
    enabled_->SetEnabled(canEdit);
    remove_->SetEnabled(canEdit);
    // 푸는 데 끼지 못하는 솔버의 이름은 흐리다(UE).
    title_->SetColor(ui::ColorRef{solver->isEnabled && problem.IsEmpty()
                                      ? ui::ColorSource::Foreground
                                      : ui::ColorSource::SubduedForeground});
    Result<void> shown =
        enabled_->SetState(solver->isEnabled ? ui::CheckState::Checked : ui::CheckState::Unchecked);
    shown = shown ? title_->BindText(solver->title.Clone(), stack_.Shaper(),
                                     {.typeface = ui::Typeface::Bold, .size = ui::NormalFontSize})
                  : Move(shown);
    return shown ? ui::BindPlainLabel(*problem_, stack_.Shaper(), ui::BlankIfEmpty(problem),
                                      ui::NormalFontSize)
                 : Move(shown);
}

ui::CheckBox* IkRigSolverRow::EnabledBox() const noexcept {
    return enabled_.Get();
}

ui::TextLabel* IkRigSolverRow::TitleLabel() const noexcept {
    return title_.Get();
}

ui::TextLabel* IkRigSolverRow::ProblemLabel() const noexcept {
    return problem_.Get();
}

ui::Button* IkRigSolverRow::RemoveButton() const noexcept {
    return remove_.Get();
}

Vec2 IkRigSolverRow::ComputeDesiredSize(float) const noexcept {
    return line_ ? line_->GetDesiredSize() : Vec2{};
}

Result<void> IkRigSolverRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return line_ ? line_->ArrangeIfNeeded(
                       geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                 : Result<void>::Success();
}

Result<void> IkRigSolverRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    using namespace ik_rig_solver_row;
    if (!dropBelow_) {
        return Element::OnPaintOverlay(list, layer);
    }

    const ui::Geometry& row = GetGeometry();
    const float y = *dropBelow_ ? row.size.y - DropLineThickness : 0.0f;
    return list.TryAddBrush(
        row.MakeChild({row.size.x, DropLineThickness}, {1, 0, 0, 1, 0, y}, {}, {}), DropLineBrush(),
        list.Theme().Get(ui::ThemeSlot::Primary), layer);
}

// ---- 놓기 ----

bool IkRigSolverRow::IsBelow(const ui::DragEvent& event) const noexcept {
    const ui::Geometry& row = GetGeometry();
    ui::AffineTransform2D inverse;
    return row.render.TryInverse(inverse) &&
           inverse.Apply(event.pointer.position).y >= row.size.y * 0.5f;
}

void IkRigSolverRow::SetDropLine(Optional<bool> isBelow) noexcept {
    const bool isSame = dropBelow_ ? isBelow && *dropBelow_ == *isBelow : !isBelow;
    if (!isSame) {
        dropBelow_ = isBelow;
        InvalidatePaint();
    }
}

ui::DragOverReply IkRigSolverRow::OnDragOver(const ui::DragEvent& event) noexcept {
    const bool isBelow = IsBelow(event);
    const ui::DragOverReply reply = stack_.JudgeMove(event, item_.key, isBelow);
    SetDropLine(reply == ui::DragOverReply::Accept ? Optional<bool>(isBelow) : Optional<bool>());
    return reply;
}

void IkRigSolverRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetDropLine({});
    stack_.LeaveDrop(event);
}

bool IkRigSolverRow::OnDrop(const ui::DragEvent& event) noexcept {
    SetDropLine({});
    return stack_.DropMove(event, item_.key, IsBelow(event));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
