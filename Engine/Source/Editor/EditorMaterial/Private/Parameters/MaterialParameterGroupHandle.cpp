#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParameterGroupHandle.h"

#include "../EditorMaterialLog.h"
#include "MaterialParameterGroupDragOperation.h"
#include "MaterialParameterListing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral DragGroupToolTip =
    Loc("MaterialEditor.Parameters.DragGroupToolTip", "Drag to move this group");

constexpr Vec2 GripSize{16.0f, 16.0f};
constexpr float GripAfter = 4.0f;
constexpr float GroupDropLineThickness = 2.0f;

ui::Brush GroupLineBrush() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

} // namespace

MaterialParameterGroupHandle::MaterialParameterGroupHandle(Allocator& allocator) noexcept
    : Frame(allocator), allocator_(allocator), group_(allocator) {
}

MaterialParameterGroupHandle::~MaterialParameterGroupHandle() noexcept = default;

Result<SharedPtr<MaterialParameterGroupHandle>>
MaterialParameterGroupHandle::Make(Allocator& allocator,
                                   MaterialParameterGroupHandleArgs&& args) noexcept {
    using HandleResult = Result<SharedPtr<MaterialParameterGroupHandle>>;
    if (!args.shaper) {
        return HandleResult::Failure(ErrorCode::InvalidArgument);
    }

    auto handle = SharedPtr<MaterialParameterGroupHandle>::TryMake(allocator, allocator);
    if (!handle) {
        return handle;
    }

    MaterialParameterGroupHandle& made = *handle.Value();
    Result<void> built = made.group_.TryAssign(args.group);
    made.args_ = Move(args);
    // 부른 쪽의 글은 줄보다 먼저 사라질 수 있다.
    made.args_.group = made.group_.View();
    if (built) {
        built = made.Build();
    }

    return built ? Move(handle) : HandleResult::Failure(built.Error());
}

Result<void> MaterialParameterGroupHandle::Build() noexcept {
    auto grip = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!grip) {
        return Result<void>::Failure(grip.Error());
    }

    grip_ = Move(grip.Value());
    grip_->SetDesiredSize(GripSize);
    grip_->SetCursorOverride(input::MouseCursor::Move);
    Result<void> made = grip_->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::DragHandle, GripSize, ui::ThemeSlot::Foreground));
    if (made) {
        made = ui::SetTextToolTip(*grip_, allocator_, args_.shaper, Text(DragGroupToolTip));
    }

    // 손잡이는 줄의 오른쪽 끝이다. 나머지 자리는 비어 있고 칠하지 않는다.
    if (made) {
        made = SetStyleBrush(ui::StyleBrush::None());
    }

    if (made) {
        made = SetPadding({0.0f, 0.0f, GripAfter, 0.0f});
    }

    if (!made) {
        return made;
    }

    SetContentAlignment(ui::StackAlignment::End, ui::StackAlignment::Center);
    return TryAddChild(grip_);
}

bool MaterialParameterGroupHandle::IsReadOnly() const noexcept {
    return args_.isReadOnly.IsBound() && args_.isReadOnly.Execute();
}

const ui::Geometry& MaterialParameterGroupHandle::RowGeometry() const noexcept {
    const ui::Element* row = Parent();
    return row != nullptr ? row->GetGeometry() : GetGeometry();
}

ui::PointerReply
MaterialParameterGroupHandle::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 손잡이 밖의 누름은 줄이 받아 펼침을 바꾼다.
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left &&
        grip_ && grip_->GetGeometry().Contains(event.position)) {
        return {.handled = true, .detectDrag = !IsReadOnly()};
    }

    return Frame::OnPointerEvent(event);
}

ui::PointerReply MaterialParameterGroupHandle::OnDragDetected(const ui::PointerEvent&) noexcept {
    String group(allocator_);
    Result<void> named = group.TryAssign(group_.View());
    auto drag =
        named ? SharedPtr<MaterialParameterGroupDragOperation>::TryMake(allocator_, args_.shaper,
                                                                        args_.tab, Move(group))
              : Result<SharedPtr<MaterialParameterGroupDragOperation>>::Failure(named.Error());
    if (!drag) {
        Log::Warning(LogEditorMaterial, "The parameter group could not be dragged ({Error})",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(Text::FromValue(group_.View()));
    return {.handled = true, .beginDrag = drag.Value()};
}

MaterialParameterGroupHandle::DropSide
MaterialParameterGroupHandle::SideAt(const ui::DragEvent& event) const noexcept {
    const auto* drag =
        ui::DragOperationCast<MaterialParameterGroupDragOperation>(event.operation.Get());
    const ui::Geometry& row = RowGeometry();
    ui::AffineTransform2D inverse;
    if (drag == nullptr || drag->Tab() != args_.tab ||
        SameMaterialParameterGroup(drag->Group(), group_.View()) || IsReadOnly() ||
        !row.render.TryInverse(inverse)) {
        return DropSide::None;
    }

    return inverse.Apply(event.pointer.position).y >= row.size.y * 0.5f ? DropSide::Below
                                                                        : DropSide::Above;
}

void MaterialParameterGroupHandle::SetSide(DropSide side) noexcept {
    if (side_ != side) {
        side_ = side;
        InvalidatePaint();
    }
}

ui::DragOverReply MaterialParameterGroupHandle::OnDragOver(const ui::DragEvent& event) noexcept {
    SetSide(SideAt(event));
    auto* drag = ui::DragOperationCast<MaterialParameterGroupDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply reply =
        side_ == DropSide::None ? ui::DragOverReply::Unhandled : ui::DragOverReply::Accept;
    drag->SetVerdict(reply);
    return reply;
}

void MaterialParameterGroupHandle::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetSide(DropSide::None);
    auto* drag = ui::DragOperationCast<MaterialParameterGroupDragOperation>(event.operation.Get());
    if (drag != nullptr) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool MaterialParameterGroupHandle::OnDrop(const ui::DragEvent& event) noexcept {
    const DropSide side = SideAt(event);
    SetSide(DropSide::None);
    const auto* drag =
        ui::DragOperationCast<MaterialParameterGroupDragOperation>(event.operation.Get());
    if (side == DropSide::None || drag == nullptr) {
        return false;
    }

    args_.drop.ExecuteIfBound(drag->Group(), side == DropSide::Above);
    return true;
}

Result<void> MaterialParameterGroupHandle::OnPaintOverlay(ui::PaintList& list,
                                                          int32 layer) const noexcept {
    if (side_ == DropSide::None) {
        return Frame::OnPaintOverlay(list, layer);
    }

    const ui::Geometry& row = RowGeometry();
    const float y = side_ == DropSide::Above ? 0.0f : row.size.y - GroupDropLineThickness;
    return list.TryAddBrush(
        row.MakeChild({row.size.x, GroupDropLineThickness}, {1, 0, 0, 1, 0, y}, {}, {}),
        GroupLineBrush(), list.Theme().Get(ui::ThemeSlot::Primary), layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
