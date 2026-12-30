#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Optional 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 3 — UE SPropertyEditorOptional·
// PropertyCustomizationHelpers MakeSetOptionalButton·MakeClearOptionalButton).
namespace rocks::editor {

namespace {

// UE와 같은 문구다(PropertyCustomizationHelpers.cpp 230·301행, SPropertyEditorOptional.cpp
// 43–45행).
constexpr TextLiteral SetToValueText = Loc("Inspector.Optional.SetToValue", "Set to Value");
constexpr TextLiteral SetToValueToolTip =
    Loc("Inspector.Optional.SetToValueToolTip", "Set Optional to default value.");
constexpr TextLiteral ClearOptionalToolTip =
    Loc("Inspector.Optional.ClearToolTip", "Clear Optional");

// 대상마다 set 여부가 다를 때의 콤보 선택지다(UE와 같은 순서 — 0은 지금 상태 표시). 글자는 선택지
// 식별용이고 보이는 글은 아래 Loc 글이다(labelFor).
constexpr StringView MultipleStatesOptions[] = {"Multiple States", "Set all to Value",
                                                "Set all to None"};
constexpr TextLiteral MultipleStatesTexts[] = {
    Loc("Inspector.Optional.MultipleStates", "Multiple States"),
    Loc("Inspector.Optional.SetAllToValue", "Set all to Value"),
    Loc("Inspector.Optional.SetAllToNone", "Set all to None")};
static_assert(sizeof(MultipleStatesTexts) / sizeof(MultipleStatesTexts[0]) ==
              sizeof(MultipleStatesOptions) / sizeof(MultipleStatesOptions[0]));
constexpr int32 MultipleStatesOption = 0;
constexpr int32 SetAllToValueOption = 1;
constexpr int32 SetAllToNoneOption = 2;

void SubmitOptional(const FieldHandle& handle, bool set) noexcept {
    if (auto done = handle.SetOptional(set); !done) {
        WarnHandleError(handle, set ? "set" : "clear", done.Error());
    }
}

Result<InspectorValueCell> MakeSetButton(const InspectorValueArgs& args) noexcept {
    auto label =
        ui::MakePlainLabel(args.allocator, args.ui.shaper, Text(SetToValueText), args.ui.fontSize);
    auto button = SharedPtr<ui::Button>::TryMake(args.allocator, args.allocator);
    if (!label || !button) {
        return Result<InspectorValueCell>::Failure(!label ? label.Error() : button.Error());
    }

    const FieldHandle handle = args.handle;
    auto built =
        button.Value()->Construct({.content = label.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda(
                                       [handle]() noexcept { SubmitOptional(handle, true); })});
    if (built) {
        built = ui::SetTextToolTip(*button.Value(), args.allocator, args.ui.shaper,
                                   Text(SetToValueToolTip));
    }

    if (!built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    button.Value()->SetEnabled(!args.item.readOnly);
    return Result<InspectorValueCell>::Success(InspectorValueCell{.element = button.Value()});
}

Result<SharedPtr<ui::Button>> MakeClearButton(const InspectorValueArgs& args) noexcept {
    const FieldHandle handle = args.handle;
    auto button = MakeValueIconButton(
        args, ui::icons::CloseSmall, Text(ClearOptionalToolTip),
        Delegate<void()>::CreateLambda([handle]() noexcept { SubmitOptional(handle, false); }));
    if (button) {
        button.Value()->SetEnabled(!args.item.readOnly);
    }

    return button;
}

Result<InspectorValueCell> MakeStatesCombo(const InspectorValueArgs& args) noexcept {
    auto combo =
        SharedPtr<ui::TextComboBox>::TryMake(args.allocator, args.allocator, args.ui.shaper);
    if (!combo) {
        return Result<InspectorValueCell>::Failure(combo.Error());
    }

    const FieldHandle handle = args.handle;
    auto made = combo.Value()->Initialize(
        {.options = Span<const StringView>(MultipleStatesOptions),
         .selected = MultipleStatesOption,
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [handle](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 // 코드가 고른 것(Direct — 다시 보이기)은 사용자 편집이 아니다.
                 if (cause == ui::SelectionCause::Direct) {
                     return;
                 }

                 if (index == SetAllToValueOption || index == SetAllToNoneOption) {
                     SubmitOptional(handle, index == SetAllToValueOption);
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([](usize index) noexcept {
             return index < sizeof(MultipleStatesTexts) / sizeof(MultipleStatesTexts[0])
                        ? Text(MultipleStatesTexts[index])
                        : Text{};
         })});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    combo.Value()->SetEnabled(!args.item.readOnly);
    // 다시 보이기는 고름을 지금 상태 표시로 되돌린다(모양이 바뀌면 원본이 다시 짓는다).
    const auto sync = [](ui::Element& element, const InspectorValueArgs&) noexcept {
        auto* shown = ui::ElementCast<ui::TextComboBox>(&element);
        if (shown == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (shown->SelectedIndex() == MultipleStatesOption) {
            return Result<void>::Success();
        }

        return shown->Select(MultipleStatesOption, ui::SelectionCause::Direct);
    };
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = combo.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

// 안쪽 칸(없으면 null — platforms면 플랫폼별 값의 머리 칸) 뒤에 지우기 단추를 둔 줄이다.
Result<InspectorValueCell> MakeSetRow(const InspectorValueArgs& args, InspectorValueFactory inner,
                                      bool platforms) noexcept {
    InspectorValueCell inside;
    if (inner != nullptr) {
        auto made = platforms ? MakePlatformHeaderValue(args, inner) : inner(args);
        if (!made) {
            return Result<InspectorValueCell>::Failure(made.Error());
        }

        inside = Move(made.Value());
    }

    auto clear = MakeClearButton(args);
    if (!clear) {
        return Result<InspectorValueCell>::Failure(clear.Error());
    }

    return MakeButtonRow(args, Move(inside), clear.Value(), ui::StackAlignment::Fill, nullptr);
}

} // namespace

Result<InspectorValueCell> MakeOptionalValue(const InspectorValueArgs& args,
                                             const InspectorShape& shape,
                                             InspectorValueFactory inner, bool platforms) noexcept {
    switch (shape.state) {
    case InspectorShapeState::Same:
        // set이면 안쪽 칸(단일 값·struct 사용자 정의 공장 — 일반 값 struct는 공장이 없어 단추만)
        // 뒤에 지우기 단추, unset이면 "Set to Value" 단추다.
        return shape.set ? MakeSetRow(args, inner, platforms) : MakeSetButton(args);
    case InspectorShapeState::Different:
        return MakeStatesCombo(args);
    case InspectorShapeState::Unreadable:
        break;
    }

    // 읽지 못한 행은 빈 칸이다(읽기 실패 Warning은 원본이 냈다).
    auto empty = SharedPtr<ui::Frame>::TryMake(args.allocator, args.allocator);
    if (!empty) {
        return Result<InspectorValueCell>::Failure(empty.Error());
    }

    if (auto cleared = empty.Value()->SetStyleBrush(ui::StyleBrush::None()); !cleared) {
        return Result<InspectorValueCell>::Failure(cleared.Error());
    }

    return Result<InspectorValueCell>::Success(InspectorValueCell{.element = empty.Value()});
}

} // namespace rocks::editor
