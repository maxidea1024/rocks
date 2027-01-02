#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditSelectedWeightsRows.h"

#include "EditSelectedWeightsLook.h"
#include "SkinWeightControls.h"
#include "SkinWeightTable.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <MeshModelingTools/Tools/EditSkinWeightsActions.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace edit_selected_weights_rows_file {

using namespace edit_selected_weights_look;

constexpr StringView SelectionCategoryName = "Edit Selection";
constexpr StringView WeightsCategoryName = "Edit Weights";

// UE WeightEditVerticalPadding, WeightEditHorizontalPadding, WeightEditingLabelsPercent다.
constexpr float RowPadding = 4.0f;
constexpr float CellPadding = 2.0f;
constexpr float LabelWeight = 0.4f;

constexpr double NeutralFlood(EditSkinWeightsFloodMode mode) noexcept {
    return mode == EditSkinWeightsFloodMode::Multiply ? 1.0 : 0.0;
}

constexpr SkinWeightRange FloodRange(EditSkinWeightsFloodMode mode) noexcept {
    return mode == EditSkinWeightsFloodMode::Multiply
               ? SkinWeightRange{.minimum = 0.0, .maximum = 2.0}
               : SkinWeightRange{.minimum = -1.0, .maximum = 1.0};
}

// 행의 폭을 weight만큼 나눠 갖는 칸이다.
ui::StackSlot CellSlot(float weight = 1.0f) noexcept {
    ui::StackSlot slot = ui::Fill(weight);
    slot.before = CellPadding;
    slot.after = CellPadding;
    slot.crossBefore = RowPadding;
    slot.crossAfter = RowPadding;
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

template <class Made>
Result<SharedPtr<ui::Element>> AsElement(Result<SharedPtr<Made>>&& made) {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    return made ? ElementResult::Success(SharedPtr<ui::Element>(Move(made.Value())))
                : ElementResult::Failure(made.Error());
}

// 만든 것을 줄에 넣는다. 만들지 못했으면 그 오류다.
template <class Made>
Result<void> AddCell(ui::HorizontalStack& row, const Result<SharedPtr<Made>>& made,
                     float weight = 1.0f) noexcept {
    return made ? row.TryAddSlot(made.Value(), CellSlot(weight))
                : Result<void>::Failure(made.Error());
}

} // namespace edit_selected_weights_rows_file

using namespace edit_selected_weights_rows_file;

EditSelectedWeightsRows::EditSelectedWeightsRows(const SkinWeightPanelLink& link) noexcept
    : link_(link) {
}

Result<void> EditSelectedWeightsRows::Customize(InspectorLayoutBuilder& layout) noexcept {
    rowUi_ = layout.RowUi();
    auto added = layout.EditCategory(SelectionCategoryName, InspectorCategoryPriority::Important,
                                     Text(text::SelectionCategory));
    if (added) {
        added = layout.SetInitiallyCollapsed(SelectionCategoryName);
    }

    if (added) {
        added = layout.EditCategory(WeightsCategoryName, InspectorCategoryPriority::Important,
                                    Text(text::WeightsCategory));
    }

    if (added) {
        added = layout.SetInitiallyCollapsed(WeightsCategoryName);
    }

    for (usize index = 0; added && index < RowCount; ++index) {
        const Row row = static_cast<Row>(index);
        InspectorCustomRow custom;
        custom.tag = LookOf(row).tag;
        custom.name = Text(LookOf(row).name);
        custom.editsTargets = true;
        custom.makeWholeRow = InspectorRowFactory::CreateLambda(
            [this, row](Allocator& allocator) noexcept { return MakeRow(allocator, row); });
        added = layout.AddCustomRow(row < Row::Empty ? SelectionCategoryName : WeightsCategoryName,
                                    Move(custom));
    }

    return added;
}

EditSelectedWeightsRows::ElementResult EditSelectedWeightsRows::MakeRow(Allocator& allocator,
                                                                        Row row) noexcept {
    ElementResult made = row == Row::Element  ? MakeElementBar(allocator)
                         : row == Row::Empty  ? MakeEmptyText(allocator)
                         : row == Row::Flood  ? MakeFlood(allocator)
                         : row == Row::Mirror ? MakeMirror(allocator)
                         : row == Row::Table  ? MakeTable(allocator)
                                              : MakeCommands(allocator, row);
    if (made) {
        rows_[static_cast<usize>(row)] = WeakPtr<ui::Element>(made.Value());
        // 새로 지은 행도 지금 켜짐에 맞춘다.
        Follow();
    }

    return made;
}

EditSelectedWeightsRows::ElementResult
EditSelectedWeightsRows::MakeElementBar(Allocator& allocator) noexcept {
    struct Look {
        EditSkinWeightsElement element;
        TextLiteral text;
        TextLiteral toolTip;
        ui::VectorImageKey icon;
    };
    constexpr Look Looks[] = {{EditSkinWeightsElement::Vertices, text::Vertices,
                               text::VerticesToolTip,
                               ui::VectorImageKey::FromPath("MeshModeling/SelectVertices")},
                              {EditSkinWeightsElement::Edges, text::Edges, text::EdgesToolTip,
                               ui::VectorImageKey::FromPath("MeshModeling/SelectEdges")},
                              {EditSkinWeightsElement::Faces, text::Faces, text::FacesToolTip,
                               ui::VectorImageKey::FromPath("MeshModeling/SelectFaces")}};
    ui::ToolBarBuilder builder(allocator, rowUi_.shaper, {}, ui::ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    for (const Look& look : Looks) {
        const uint64 element = static_cast<uint64>(look.element);
        builder.AddButton(Text(look.text), look.icon,
                          {.execute = Delegate<void()>::CreateLambda(
                               [this, element]() noexcept { SelectElement(element); }),
                           .isChecked = Delegate<bool()>::CreateLambda([this, element]() noexcept {
                               const EditSkinWeightsToolSettings* const settings = link_.Settings();
                               return settings != nullptr &&
                                      static_cast<uint64>(settings->element) == element;
                           }),
                           .check = ui::MenuCheckKind::Radio},
                          Text(look.toolTip));
    }

    auto bar = builder.MakeToolBar();
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!bar || !row) {
        return ElementResult::Failure(!bar ? bar.Error() : row.Error());
    }

    // 가운데에 제 폭으로 놓는다.
    ui::StackSlot slot = CellSlot();
    slot.mainAlignment = ui::StackAlignment::Center;
    if (auto added = row.Value()->TryAddSlot(bar.Value(), slot); !added) {
        return ElementResult::Failure(added.Error());
    }

    elementBar_ = WeakPtr<ui::ToolBar>(bar.Value());
    return AsElement(Move(row));
}

Result<SharedPtr<ui::Button>>
EditSelectedWeightsRows::MakeButton(Allocator& allocator, EditSkinWeightsCommand command) noexcept {
    const CommandLook look = LookOf(command);
    auto button = MakeSkinWeightButton(
        allocator, rowUi_, look.text, look.toolTip,
        Delegate<void()>::CreateLambda([this, command]() noexcept { Run(command); }));
    if (button) {
        buttons_[static_cast<usize>(command)] = WeakPtr<ui::Button>(button.Value());
    }

    return button;
}

Result<SharedPtr<ui::SpinBox>> EditSelectedWeightsRows::MakeNumber(Allocator& allocator,
                                                                   Row row) noexcept {
    const CommandRow look = CommandsOf(row);
    auto number =
        MakeSkinWeightNumber(allocator, rowUi_, look.range, ValueOf(row),
                             look.numberToolTip == nullptr ? Text() : Text(*look.numberToolTip));
    if (number) {
        number.Value()->SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
            [this, row](double value, ui::SpinCommitReason) noexcept {
                CommitNumber(row, value);
            }));
        numbers_[static_cast<usize>(row)] = WeakPtr<ui::SpinBox>(number.Value());
    }

    return number;
}

EditSelectedWeightsRows::ElementResult EditSelectedWeightsRows::MakeCommands(Allocator& allocator,
                                                                             Row row) noexcept {
    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return ElementResult::Failure(stack.Error());
    }

    auto added = Result<void>::Success();
    if (row == Row::Affected) {
        added = AddCell(*stack.Value(),
                        MakeSkinWeightButton(
                            allocator, rowUi_, text::Affected, text::AffectedToolTip,
                            Delegate<void()>::CreateLambda([this]() noexcept {
                                if (EditSkinWeightsActions* const actions = link_.Actions();
                                    actions != nullptr) {
                                    actions->SelectAffected(IsHeld(Row::Affected, false)
                                                                ? MeshSelectionAction::Add
                                                            : IsHeld(Row::Affected, true)
                                                                ? MeshSelectionAction::Remove
                                                                : MeshSelectionAction::Replace);
                                }
                            })));
        if (added) {
            added = AddCell(*stack.Value(), MakeButton(allocator, Command::SelectBorder));
        }
    }

    const CommandRow look = CommandsOf(row);
    for (usize index = 0; added && index < look.count; ++index) {
        added = AddCell(*stack.Value(), MakeButton(allocator, look.commands[index]));
    }

    if (added && !look.field.IsEmpty()) {
        added = AddCell(*stack.Value(), MakeNumber(allocator, row));
    }

    return added ? AsElement(Move(stack)) : ElementResult::Failure(added.Error());
}

EditSelectedWeightsRows::ElementResult
EditSelectedWeightsRows::MakeEmptyText(Allocator& allocator) noexcept {
    return AsElement(
        ui::MakePlainLabel(allocator, rowUi_.shaper, Text(text::NothingSelected), rowUi_.fontSize));
}

Result<SharedPtr<ui::SegmentedControl>> EditSelectedWeightsRows::MakeBar(Allocator& allocator,
                                                                         Bar bar) noexcept {
    constexpr SkinWeightChoice Modes[] = {
        {static_cast<uint64>(EditSkinWeightsFloodMode::Add), text::Add},
        {static_cast<uint64>(EditSkinWeightsFloodMode::Multiply), text::Multiply}};
    constexpr SkinWeightChoice Axes[] = {
        {static_cast<uint64>(EditSkinWeightsAxis::X), text::AxisX},
        {static_cast<uint64>(EditSkinWeightsAxis::Y), text::AxisY},
        {static_cast<uint64>(EditSkinWeightsAxis::Z), text::AxisZ}};
    constexpr SkinWeightChoice Directions[] = {
        {static_cast<uint64>(EditSkinWeightsMirrorDirection::PositiveToNegative),
         text::PositiveToNegative},
        {static_cast<uint64>(EditSkinWeightsMirrorDirection::NegativeToPositive),
         text::NegativeToPositive}};
    const Span<const SkinWeightChoice> choices =
        bar == Bar::Flood  ? Span<const SkinWeightChoice>(Modes)
        : bar == Bar::Axis ? Span<const SkinWeightChoice>(Axes)
                           : Span<const SkinWeightChoice>(Directions);
    const TextLiteral toolTip = bar == Bar::Flood  ? text::FloodModeToolTip
                                : bar == Bar::Axis ? text::AxisToolTip
                                                   : text::DirectionToolTip;
    auto made =
        MakeSkinWeightBar(allocator, rowUi_, choices, toolTip, ValueOf(bar),
                          Delegate<void(uint64)>::CreateLambda(
                              [this, bar](uint64 value) noexcept { ChooseBar(bar, value); }));
    if (made) {
        bars_[static_cast<usize>(bar)] = WeakPtr<ui::SegmentedControl>(made.Value());
    }

    return made;
}

EditSelectedWeightsRows::ElementResult
EditSelectedWeightsRows::MakeFlood(Allocator& allocator) noexcept {
    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    const auto mode = static_cast<EditSkinWeightsFloodMode>(ValueOf(Bar::Flood));
    auto number = MakeSkinWeightNumber(allocator, rowUi_, FloodRange(mode), NeutralFlood(mode),
                                       Text(text::FloodWeightsToolTip));
    if (!stack || !number) {
        return ElementResult::Failure(!stack ? stack.Error() : number.Error());
    }

    ui::SpinBox& box = *number.Value();
    box.SetOnDragBegin(Delegate<void()>::CreateLambda([this]() noexcept { BeginFlood(); }));
    box.SetOnDragEnd(Delegate<void(double)>::CreateLambda([this](double) noexcept { EndFlood(); }));
    box.SetOnChanged(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
        if (EditSkinWeightsActions* const actions = link_.Actions();
            flooding_ && actions != nullptr) {
            actions->Slide(static_cast<float>(value));
        }
    }));
    box.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this](double value, ui::SpinCommitReason reason) noexcept {
            // 끌기는 EndFlood가 끝낸다.
            if (reason != ui::SpinCommitReason::Spin) {
                ApplyFlood(value);
            }
        }));
    numbers_[static_cast<usize>(Row::Flood)] = WeakPtr<ui::SpinBox>(number.Value());
    auto added = AddCell(*stack.Value(), MakeBar(allocator, Bar::Flood));
    if (added) {
        added = AddCell(*stack.Value(), number);
    }

    return added ? AsElement(Move(stack)) : ElementResult::Failure(added.Error());
}

EditSelectedWeightsRows::ElementResult
EditSelectedWeightsRows::MakeMirror(Allocator& allocator) noexcept {
    auto rows = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto plane = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto bars = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, Text(text::MirrorPlane), rowUi_.fontSize);
    auto button = MakeButton(allocator, Command::Mirror);
    if (!rows || !plane || !bars || !label || !button) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    ui::StackSlot half = ui::Fill(1.0f);
    half.alignment = ui::StackAlignment::Center;
    auto added = ui::SetTextToolTip(*label.Value(), allocator, rowUi_.shaper,
                                    Text(text::MirrorPlaneToolTip));
    for (const Bar bar : {Bar::Axis, Bar::Direction}) {
        if (added) {
            const auto made = MakeBar(allocator, bar);
            added = made ? bars.Value()->TryAddSlot(made.Value(), half)
                         : Result<void>::Failure(made.Error());
        }
    }

    if (added) {
        added = AddCell(*plane.Value(), label, LabelWeight);
    }

    if (added) {
        added = AddCell(*plane.Value(), bars);
    }

    if (added) {
        added = rows.Value()->TryAddSlot(plane.Value(), {});
    }

    if (added) {
        added =
            rows.Value()->TryAddSlot(button.Value(), {.before = RowPadding, .after = RowPadding});
    }

    return added ? AsElement(Move(rows)) : ElementResult::Failure(added.Error());
}

EditSelectedWeightsRows::ElementResult
EditSelectedWeightsRows::MakeTable(Allocator& allocator) noexcept {
    auto table = SharedPtr<SkinWeightTable>::TryMake(allocator, allocator, link_);
    if (!table) {
        return ElementResult::Failure(table.Error());
    }

    if (auto ready = table.Value()->Initialize(rowUi_); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    table_ = WeakPtr<SkinWeightTable>(table.Value());
    return AsElement(Move(table));
}

double EditSelectedWeightsRows::ValueOf(Row row) const noexcept {
    const EditSkinWeightsToolSettings* const settings = link_.Settings();
    if (settings == nullptr) {
        return 0.0;
    }

    switch (row) {
    case Row::InfluenceCount:
        return static_cast<double>(settings->influenceCount);
    case Row::Add:
        return static_cast<double>(settings->addValue);
    case Row::Replace:
        return static_cast<double>(settings->replaceValue);
    case Row::Average:
        return static_cast<double>(settings->averageStrength);
    case Row::Relax:
        return static_cast<double>(settings->relaxStrength);
    case Row::Prune:
        return static_cast<double>(settings->pruneThreshold);
    case Row::Clamp:
        return static_cast<double>(settings->clampCount);
    default:
        return NeutralFlood(settings->floodMode);
    }
}

uint64 EditSelectedWeightsRows::ValueOf(Bar bar) const noexcept {
    const EditSkinWeightsToolSettings* const settings = link_.Settings();
    if (settings == nullptr) {
        return 0;
    }

    return bar == Bar::Flood  ? static_cast<uint64>(settings->floodMode)
           : bar == Bar::Axis ? static_cast<uint64>(settings->mirrorAxis)
                              : static_cast<uint64>(settings->mirrorDirection);
}

void EditSelectedWeightsRows::Follow() noexcept {
    const EditSkinWeightsActions* const actions = link_.Actions();
    const bool hasSelection = actions != nullptr && actions->HasSelection();
    for (usize index = 0; index < RowCount; ++index) {
        const Row row = static_cast<Row>(index);
        if (const SharedPtr<ui::Element> shown = rows_[index].Lock(); shown) {
            if (row == Row::Empty) {
                shown->SetVisibility(hasSelection ? ui::Visibility::Collapsed
                                                  : ui::Visibility::HitTestInvisible);
            } else if (NeedsSelection(row)) {
                shown->SetEnabled(hasSelection);
            }
        }

        // 고치는 중인 칸은 그대로 둔다. 유한한 수라 실패하지 않는다.
        if (const SharedPtr<ui::SpinBox> number = numbers_[index].Lock();
            number && !number->IsDragging() && !number->IsEditing()) {
            (void)number->SetValue(ValueOf(row));
        }
    }

    if (const SharedPtr<ui::Button> border = ButtonOf(Command::SelectBorder); border) {
        border->SetEnabled(hasSelection);
    }

    for (usize index = 0; index < static_cast<usize>(Bar::Count); ++index) {
        const Bar bar = static_cast<Bar>(index);
        const SharedPtr<ui::SegmentedControl> control = bars_[index].Lock();
        const uint64 value = ValueOf(bar);
        if (control && !control->HasValue(value)) {
            // 있는 값 하나라 실패하지 않는다.
            (void)control->SetValues(Span<const uint64>(&value, 1));
            if (bar == Bar::Flood) {
                ResetFlood();
            }
        }
    }

    if (const SharedPtr<SkinWeightTable> table = table_.Lock(); table) {
        table->Follow();
    }
}

bool EditSelectedWeightsRows::IsHeld(Row row, bool control) const noexcept {
    const SharedPtr<ui::Element> shown = ShownRow(row);
    const ui::Application* const application = shown ? ui::Application::Find(*shown) : nullptr;
    if (application == nullptr) {
        return false;
    }

    const uint32 user = application->LastInputUser();
    return control ? application->IsControlDown(user) : application->IsShiftDown(user);
}

void EditSelectedWeightsRows::Run(EditSkinWeightsCommand command) noexcept {
    if (EditSkinWeightsActions* const actions = link_.Actions(); actions != nullptr) {
        actions->Run(command);
    }
}

void EditSelectedWeightsRows::SelectElement(uint64 element) noexcept {
    if (EditSkinWeightsActions* const actions = link_.Actions(); actions != nullptr) {
        actions->SetElement(static_cast<EditSkinWeightsElement>(element),
                            IsHeld(Row::Element, true));
    }
}

void EditSelectedWeightsRows::CommitNumber(Row row, double value) noexcept {
    // 글을 고치지 않고 떠날 때의 확정은 되돌리기를 남기지 않는다.
    if (value == ValueOf(row)) {
        return;
    }

    const CommandRow look = CommandsOf(row);
    if (look.range.isInteger) {
        link_.SetInteger(look.field, static_cast<int64>(value));
    } else {
        link_.SetNumber(look.field, value);
    }

    Follow();
}

void EditSelectedWeightsRows::ChooseBar(Bar bar, uint64 value) noexcept {
    switch (bar) {
    case Bar::Flood:
        link_.SetEnum("floodMode", TypeIdOf<EditSkinWeightsFloodMode>(), value);
        ResetFlood();
        break;
    case Bar::Axis:
        link_.SetEnum("mirrorAxis", TypeIdOf<EditSkinWeightsAxis>(), value);
        break;
    default:
        link_.SetEnum("mirrorDirection", TypeIdOf<EditSkinWeightsMirrorDirection>(), value);
        break;
    }

    Follow();
}

void EditSelectedWeightsRows::BeginFlood() noexcept {
    EditSkinWeightsActions* const actions = link_.Actions();
    const bool multiplies =
        ValueOf(Bar::Flood) == static_cast<uint64>(EditSkinWeightsFloodMode::Multiply);
    flooding_ =
        actions != nullptr && actions->BeginSlide(multiplies ? EditSkinWeightsSlide::Multiply
                                                             : EditSkinWeightsSlide::Add);
}

void EditSelectedWeightsRows::EndFlood() noexcept {
    if (flooding_) {
        flooding_ = false;
        if (EditSkinWeightsActions* const actions = link_.Actions(); actions != nullptr) {
            actions->EndSlide();
        }
    }

    ResetFlood();
}

void EditSelectedWeightsRows::ApplyFlood(double value) noexcept {
    if (flooding_ || value == ValueOf(Row::Flood)) {
        return;
    }

    BeginFlood();
    if (EditSkinWeightsActions* const actions = link_.Actions(); flooding_ && actions != nullptr) {
        actions->Slide(static_cast<float>(value));
    }

    EndFlood();
}

void EditSelectedWeightsRows::ResetFlood() noexcept {
    const SharedPtr<ui::SpinBox> number = NumberOf(Row::Flood);
    if (!number) {
        return;
    }

    // 두 방식의 범위는 저마다 바르고 중립값을 담으므로 실패하지 않는다.
    const auto mode = static_cast<EditSkinWeightsFloodMode>(ValueOf(Bar::Flood));
    const SkinWeightRange range = FloodRange(mode);
    (void)number->SetValueRange(range.minimum, range.maximum);
    (void)number->SetValue(NeutralFlood(mode));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
