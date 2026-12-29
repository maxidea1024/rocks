#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputMappingRow.h"

#include "EditorInputActionsLog.h"
#include "InputMappingDragOperation.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral DragToolTipText =
    Loc("InputEditor.Mapping.DragToolTip", "Drag to change the order");

constexpr Vec2 HandleSize{16.0f, 16.0f};
constexpr float PartGap = 4.0f;
constexpr float ContentMinWidth = 80.0f;
constexpr float DropLineThickness = 2.0f;

ui::Brush LineBrush() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

ui::StackSlot PartSlot() noexcept {
    return {.after = PartGap, .alignment = ui::StackAlignment::Center};
}

} // namespace

InputMappingRow::InputMappingRow(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Horizontal), allocator_(allocator) {
}

InputMappingRow::~InputMappingRow() noexcept = default;

Result<SharedPtr<InputMappingRow>> InputMappingRow::Make(Allocator& allocator,
                                                         const InspectorRowUi& ui,
                                                         InputMappingRowArgs&& args) noexcept {
    using RowResult = Result<SharedPtr<InputMappingRow>>;
    if (!ui.shaper || !args.content) {
        return RowResult::Failure(ErrorCode::InvalidArgument);
    }

    auto row = SharedPtr<InputMappingRow>::TryMake(allocator, allocator);
    if (!row) {
        return row;
    }

    row.Value()->shaper_ = ui.shaper;
    row.Value()->args_ = Move(args);
    const Result<void> built = row.Value()->Build();
    return built ? Move(row) : RowResult::Failure(built.Error());
}

Result<void> InputMappingRow::Build() noexcept {
    Result<void> built = AddHandle();
    if (built) {
        built = TryAddSlot(args_.content, {.rule = ui::StackSizeRule::Fill,
                                           .minSize = ContentMinWidth,
                                           .after = PartGap,
                                           .alignment = ui::StackAlignment::Center});
    }

    return built ? AddButtons() : Result<void>::Failure(built.Error());
}

Result<void> InputMappingRow::AddHandle() noexcept {
    auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    handle_ = Move(handle.Value());
    handle_->SetDesiredSize(HandleSize);
    handle_->SetEnabled(!args_.isReadOnly);
    handle_->SetCursorOverride(input::MouseCursor::Move);
    Result<void> made = handle_->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::DragHandle, HandleSize, ui::ThemeSlot::Foreground));
    if (made) {
        made = ui::SetTextToolTip(*handle_, allocator_, shaper_, Text(DragToolTipText));
    }

    return made ? TryAddSlot(handle_, PartSlot()) : Result<void>::Failure(made.Error());
}

Result<void> InputMappingRow::AddButtons() noexcept {
    if (args_.add.IsBound()) {
        auto add = ui::MakeIconButton(
            allocator_, shaper_, ui::icons::PlusCircle, args_.addToolTip,
            Delegate<void()>::CreateLambda([this]() noexcept { args_.add.ExecuteIfBound(); }));
        if (!add) {
            return Result<void>::Failure(add.Error());
        }

        add_ = Move(add.Value());
        add_->SetEnabled(!args_.isReadOnly);
        if (auto added = TryAddSlot(add_, PartSlot()); !added) {
            return added;
        }
    }

    auto remove = ui::MakeIconButton(
        allocator_, shaper_, ui::icons::Delete, args_.removeToolTip,
        Delegate<void()>::CreateLambda([this]() noexcept { args_.remove.ExecuteIfBound(); }));
    if (!remove) {
        return Result<void>::Failure(remove.Error());
    }

    remove_ = Move(remove.Value());
    remove_->SetEnabled(!args_.isReadOnly);
    return TryAddSlot(remove_, PartSlot());
}

ui::PointerReply InputMappingRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left &&
        !args_.isReadOnly && handle_ && handle_->GetGeometry().Contains(event.position)) {
        return {.handled = true, .detectDrag = true};
    }

    return StackPanel::OnPointerEvent(event);
}

ui::PointerReply InputMappingRow::OnDragDetected(const ui::PointerEvent&) noexcept {
    auto drag = SharedPtr<InputMappingDragOperation>::TryMake(allocator_, shaper_, args_.owner,
                                                              args_.place);
    if (!drag) {
        Log::Warning(LogEditorInputActions, "The input mapping could not be dragged ({Error})",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(args_.label.IsBound() ? args_.label.Execute() : Text());
    return {.handled = true, .beginDrag = drag.Value()};
}

Optional<InputDropSide> InputMappingRow::SideAt(const ui::DragEvent& event) const noexcept {
    const auto* drag = ui::DragOperationCast<InputMappingDragOperation>(event.operation.Get());
    ui::AffineTransform2D inverse;
    if (drag == nullptr || drag->Owner() != args_.owner || args_.isReadOnly ||
        !GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    const bool isLower = inverse.Apply(event.pointer.position).y >= GetGeometry().size.y * 0.5f;
    const InputDropSide side = isLower ? InputDropSide::Below : InputDropSide::Above;
    return CanDropInputMapping(drag->Place(), args_.place, side) ? Optional<InputDropSide>(side)
                                                                 : Optional<InputDropSide>();
}

void InputMappingRow::SetSide(Optional<InputDropSide> side) noexcept {
    if (side_ != side) {
        side_ = side;
        InvalidatePaint();
    }
}

ui::DragOverReply InputMappingRow::OnDragOver(const ui::DragEvent& event) noexcept {
    SetSide(SideAt(event));
    auto* drag = ui::DragOperationCast<InputMappingDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply reply =
        side_ ? ui::DragOverReply::Accept : ui::DragOverReply::Unhandled;
    drag->SetVerdict(reply);
    return reply;
}

void InputMappingRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetSide({});
    if (auto* drag = ui::DragOperationCast<InputMappingDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool InputMappingRow::OnDrop(const ui::DragEvent& event) noexcept {
    const Optional<InputDropSide> side = SideAt(event);
    SetSide({});
    const auto* drag = ui::DragOperationCast<InputMappingDragOperation>(event.operation.Get());
    if (!side || drag == nullptr) {
        return false;
    }

    args_.drop.ExecuteIfBound(drag->Place(), side.Value());
    return true;
}

Result<void> InputMappingRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    if (!side_) {
        return StackPanel::OnPaintOverlay(list, layer);
    }

    const ui::Geometry& geometry = GetGeometry();
    const float y =
        side_.Value() == InputDropSide::Above ? 0.0f : geometry.size.y - DropLineThickness;
    return list.TryAddBrush(
        geometry.MakeChild({geometry.size.x, DropLineThickness}, {1, 0, 0, 1, 0, y}, {}, {}),
        LineBrush(), list.Theme().Get(ui::ThemeSlot::Primary), layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
