#include "ClothPaintLayout.h"

#include "../ClothingState.h"
#include "ClothPaintMode.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <Inspector/InspectorStructRows.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 설정에는 없는 배치 전용 범주다(UE "ClothPainting").
constexpr StringView ClothPaintingCategory = "Cloth Painting";
constexpr StringView ClothPaintToolCategory = "Tool Settings";
constexpr TextLiteral ClothPaintingText = Loc("MeshEditor.ClothPaint.Category", "Cloth Painting");
constexpr TextLiteral ClothPaintToolText = Loc("MeshEditor.ClothPaint.Tool", "Tool");
constexpr TextLiteral ClothSmoothMeshText = Loc("MeshEditor.ClothPaint.SmoothMesh", "Smooth Mesh");
constexpr TextLiteral ClothSmoothMeshTip =
    Loc("MeshEditor.ClothPaint.SmoothMeshToolTip",
        "Applies the smooth operation to the whole mesh at once.");

// 도구 이름이다(ClothPaintTool 차례 — UE GetDisplayName).
constexpr TextLiteral ClothPaintToolNames[ClothPaintToolCount] = {
    Loc("MeshEditor.ClothPaint.Tool.Brush", "Brush"),
    Loc("MeshEditor.ClothPaint.Tool.Gradient", "Gradient"),
    Loc("MeshEditor.ClothPaint.Tool.Smooth", "Smooth"),
    Loc("MeshEditor.ClothPaint.Tool.Fill", "Fill"),
};
constexpr StringView ClothPaintToolOptions[ClothPaintToolCount] = {"Brush", "Gradient", "Smooth",
                                                                   "Fill"};

// 도구 하나에만 딸린 설정 필드다.
struct ClothPaintToolField {
    StringView field;
    ClothPaintTool tool;
};

constexpr ClothPaintToolField ClothPaintToolFields[] = {
    {"paintValue", ClothPaintTool::Brush},
    {"gradientStartValue", ClothPaintTool::Gradient},
    {"gradientEndValue", ClothPaintTool::Gradient},
    {"gradientUsesBrush", ClothPaintTool::Gradient},
    {"smoothStrength", ClothPaintTool::Smooth},
    {"fillThreshold", ClothPaintTool::Fill},
    {"fillValue", ClothPaintTool::Fill},
};

} // namespace

bool IsClothPaintFieldShown(StringView field, ClothPaintTool tool) noexcept {
    for (const ClothPaintToolField& row : ClothPaintToolFields) {
        if (row.field == field) {
            return row.tool == tool;
        }
    }

    return true;
}

ClothPaintLayout::ClothPaintLayout(SettingsSectionEditing& editing, SharedPtr<ClothingState> state,
                                   ClothPaintMode& mode) noexcept
    : editing_(editing), state_(Move(state)), mode_(mode), layouts_{MakeLayout()} {
}

InspectorInstanceLayout ClothPaintLayout::MakeLayout() noexcept {
    return {.type = TypeIdOf<SettingsSectionObject>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &ClothPaintLayout::Customize)};
}

void ClothPaintLayout::Sync() noexcept {
    if (shownTool_ != mode_.Tool()) {
        refresh_.Request();
    }

    if (const SharedPtr<ui::Button> button = smoothButton_.Lock()) {
        button->SetEnabled(CanSmoothMesh());
    }
}

Result<void> ClothPaintLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    shownTool_ = mode_.Tool();
    if (auto hidden = layout.HideField("value"); !hidden) {
        return hidden;
    }

    if (auto added = AddToolRow(layout); !added) {
        return added;
    }

    const ClothPaintTool tool = shownTool_;
    if (auto added = AddStructFieldRows(
            layout, {.path = "value",
                     .schema = &GeneratedType<ClothPaintSettings>::Schema(),
                     .filter = Delegate<bool(const FieldSchema&)>::CreateLambda(
                         [tool](const FieldSchema& field) noexcept {
                             const Span<const char> name = EffectiveToolName(field);
                             return IsClothPaintFieldShown(StringView(name.Data(), name.Size()),
                                                           tool);
                         })});
        !added) {
        return added;
    }

    if (tool == ClothPaintTool::Smooth) {
        if (auto added = AddSmoothMeshRow(layout); !added) {
            return added;
        }
    }

    const StringView order[] = {ClothPaintingCategory, "View", "Visualization",
                                ClothPaintToolCategory, "Brush"};
    return layout.SortCategories(order);
}

Result<void> ClothPaintLayout::AddToolRow(InspectorLayoutBuilder& layout) noexcept {
    if (auto edited = layout.EditCategory(ClothPaintingCategory, InspectorCategoryPriority::Default,
                                          Text(ClothPaintingText));
        !edited) {
        return edited;
    }

    InspectorCustomRow row;
    row.tag = "Tool";
    row.name = Text(ClothPaintToolText);
    row.makeValue = InspectorRowFactory::CreateRaw(this, &ClothPaintLayout::MakeToolCombo);
    return layout.AddCustomRow(ClothPaintingCategory, Move(row));
}

Result<void> ClothPaintLayout::AddSmoothMeshRow(InspectorLayoutBuilder& layout) noexcept {
    InspectorCustomRow row;
    row.tag = "SmoothMesh";
    row.name = Text(ClothSmoothMeshText);
    // 이름 칸은 비운다(UE와 같다 — 이름은 검색과 접근성에 쓰인다).
    row.makeName = InspectorRowFactory::CreateLambda([](Allocator& allocator) noexcept {
        using ElementResult = Result<SharedPtr<ui::Element>>;
        auto empty = SharedPtr<ui::StackPanel>::TryMake(allocator, allocator,
                                                        ui::StackDirection::Horizontal);
        return empty ? ElementResult::Success(empty.Value())
                     : ElementResult::Failure(empty.Error());
    });
    row.makeValue = InspectorRowFactory::CreateRaw(this, &ClothPaintLayout::MakeSmoothMeshButton);
    return layout.AddCustomRow(ClothPaintToolCategory, Move(row));
}

Result<SharedPtr<ui::Element>> ClothPaintLayout::MakeToolCombo(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!combo) {
        return ElementResult::Failure(combo.Error());
    }

    ClothPaintMode* mode = &mode_;
    auto ready = combo.Value()->Initialize(
        {.options = ClothPaintToolOptions,
         .selected = static_cast<int32>(mode_.Tool()),
         .fontSize = rowUi_.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [mode](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (index >= 0 && index < static_cast<int32>(ClothPaintToolCount)) {
                     mode->SetTool(static_cast<ClothPaintTool>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([](usize index) noexcept {
             return index < ClothPaintToolCount ? Text(ClothPaintToolNames[index]) : Text();
         })});
    return ready ? ElementResult::Success(combo.Value()) : ElementResult::Failure(ready.Error());
}

Result<SharedPtr<ui::Element>>
ClothPaintLayout::MakeSmoothMeshButton(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    // 단추가 값 칸 폭으로 늘어나지 않게 담는다.
    auto holder =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label =
        ui::MakePlainLabel(allocator, rowUi_.shaper, Text(ClothSmoothMeshText), rowUi_.fontSize);
    if (!holder || !button || !label) {
        return ElementResult::Failure(!holder   ? holder.Error()
                                      : !button ? button.Error()
                                                : label.Error());
    }

    auto ready = button.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { (void)SmoothMesh(); })});
    if (ready) {
        ready =
            ui::SetTextToolTip(*button.Value(), allocator, rowUi_.shaper, Text(ClothSmoothMeshTip));
    }

    if (ready) {
        ready =
            holder.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    button.Value()->SetEnabled(CanSmoothMesh());
    smoothButton_ = button.Value();
    return ElementResult::Success(holder.Value());
}

bool ClothPaintLayout::CanSmoothMesh() const noexcept {
    return state_->SelectedMask() != nullptr && state_->CanEdit();
}

bool ClothPaintLayout::SmoothMesh() noexcept {
    if (!CanSmoothMesh()) {
        return false;
    }

    const auto* settings = static_cast<const ClothPaintSettings*>(editing_.Value());
    if (settings == nullptr) {
        return false;
    }

    const uint64 before = state_->Generation();
    const bool smoothed = state_->Editing().SmoothMask(
        state_->ClothIndex(), state_->LodIndex(), state_->MaskIndex(), settings->smoothStrength);
    // 값이 그대로면 기록이 없으므로 마지막 일도 그대로다.
    if (smoothed && state_->Generation() != before) {
        smoothedAt_ = editing_.Document().Revision();
    }

    return smoothed;
}

} // namespace rocks::editor
