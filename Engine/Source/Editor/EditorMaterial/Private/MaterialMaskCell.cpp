#include "MaterialMaskCell.h"

#include "EditorMaterialLog.h"
#include "MaterialReferenceCell.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorMaterial/MaterialMaskValue.generated.h>
#include <EditorMaterial/MaterialMaskValue.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr usize MaskCellChannelCount = 4;
constexpr StringView MaskCellFields[MaskCellChannelCount] = {"r", "g", "b", "a"};
constexpr StringView MaskCellNames[MaskCellChannelCount] = {"R", "G", "B", "A"};
// 체크 사이의 간격이다.
constexpr float MaskCellGap = 8.0f;

ui::CheckState ReadMaskState(const InspectorValueArgs& args, usize channel) noexcept {
    FieldValue value(args.allocator);
    const auto read = args.handle.Child(MaskCellFields[channel]).Read(value);
    if (!read || read.Value() == InspectorValueState::Multiple) {
        return ui::CheckState::Indeterminate;
    }

    return value.boolean ? ui::CheckState::Checked : ui::CheckState::Unchecked;
}

void WriteMaskChannel(const FieldHandle& handle, Allocator& allocator, usize channel,
                      bool isOn) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = isOn;
    const InspectorMemberValue members[] = {{.member = MaskCellFields[channel], .value = &value}};
    // 거절된 명령은 Inspector가 알린다.
    if (auto written = handle.SetMembers(members); !written) {
        Log::Warning(LogEditorMaterial, "The component mask could not be changed ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

Result<void> SyncMaskCell(ui::Element& element, const InspectorValueArgs& args) noexcept {
    for (usize channel = 0; channel < MaskCellChannelCount; ++channel) {
        ui::Element* child = channel < element.ChildCount() ? element.ChildAt(channel) : nullptr;
        auto* check = child != nullptr ? ui::ElementCast<ui::CheckBox>(child) : nullptr;
        if (check == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto set = check->SetState(ReadMaskState(args, channel)); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::CheckBox>> MakeMaskCheck(const InspectorValueArgs& args,
                                              usize channel) noexcept {
    using CheckResult = Result<SharedPtr<ui::CheckBox>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(args.allocator, args.allocator);
    auto label = ui::MakePlainLabel(args.allocator, args.ui.shaper,
                                    Text::FromValue(MaskCellNames[channel]), args.ui.fontSize);
    if (!check || !label) {
        return CheckResult::Failure(!check ? check.Error() : label.Error());
    }

    Result<void> made = check.Value()->AddLabel(label.Value());
    if (made) {
        made = check.Value()->SetState(ReadMaskState(args, channel));
    }

    if (!made) {
        return CheckResult::Failure(made.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [handle = args.handle, allocator = &args.allocator,
         channel](ui::CheckState state) noexcept {
            WriteMaskChannel(handle, *allocator, channel, state != ui::CheckState::Unchecked);
        }));
    return check;
}

Result<InspectorValueCell> MakeMaskCell(const InspectorValueArgs& args) noexcept {
    using CellResult = Result<InspectorValueCell>;
    auto stack = SharedPtr<ui::StackPanel>::TryMake(args.allocator, args.allocator,
                                                    ui::StackDirection::Horizontal);
    if (!stack) {
        return CellResult::Failure(stack.Error());
    }

    ui::StackPanel::SlotArgs slots[MaskCellChannelCount];
    for (usize channel = 0; channel < MaskCellChannelCount; ++channel) {
        auto check = MakeMaskCheck(args, channel);
        if (!check) {
            return CellResult::Failure(check.Error());
        }

        slots[channel].align = ui::StackAlignment::Center;
        slots[channel].content = SharedPtr<ui::Element>(check.Value());
    }

    Result<void> built = stack.Value()->Construct({.slots = slots});
    if (built) {
        built = stack.Value()->SetSpacing(MaskCellGap);
    }

    if (!built) {
        return CellResult::Failure(built.Error());
    }

    return CellResult::Success(
        InspectorValueCell{.element = SharedPtr<ui::Element>(stack.Value()),
                           .sync = InspectorValueSync::CreateStatic(&SyncMaskCell)});
}

} // namespace

Result<void> RegisterMaterialMaskCell(InspectorValueEditors& editors) noexcept {
    return editors.RegisterStruct(GeneratedType<MaterialMaskValue>::Id(),
                                  MaterialReferenceCellOwner, &MakeMaskCell,
                                  {.showMembers = false});
}

} // namespace rocks::editor
