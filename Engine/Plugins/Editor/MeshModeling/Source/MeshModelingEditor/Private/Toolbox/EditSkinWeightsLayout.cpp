#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditSkinWeightsLayout.h"

#include "../MeshModelingEditorLog.h"
#include "../SkeletalMeshModeling.h"
#include "SkinWeightControls.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/MeshEditorHost.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <Object/PropertyPath.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace edit_skin_weights_layout_file {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView EditingCategory = "Weight Editing Mode";
constexpr StringView BrushCategory = "Brush";
constexpr StringView DisplayCategory = "Mesh Display";
constexpr StringView ElementDisplayCategory = "Mesh Element Display";

constexpr TextLiteral EditingName =
    Loc("MeshTools.EditSkinWeights.EditingMode", "Weight Editing Mode");
constexpr TextLiteral EditingToolTip =
    Loc("MeshTools.EditSkinWeights.EditingMode.ToolTip",
        "Brush: edit weights by painting on mesh.\n"
        "Mesh: select vertices/edges/faces to edit weights directly.\n"
        "Bones: select and manipulate bones to preview deformations.");
constexpr TextLiteral BrushText = Loc("MeshTools.EditSkinWeights.Brush", "Brush");
constexpr TextLiteral MeshText = Loc("MeshTools.EditSkinWeights.Mesh", "Mesh");
constexpr TextLiteral BonesText = Loc("MeshTools.EditSkinWeights.Bones", "Bones");

constexpr TextLiteral ModeName = Loc("MeshTools.EditSkinWeights.Mode", "Brush Mode");
constexpr TextLiteral ModeToolTip = Loc(
    "MeshTools.EditSkinWeights.Mode.ToolTip",
    "Select the operation to apply when using the brush.\n"
    "Add: adds the Strength value to the current weight.\n"
    "Replace: replaces the current weight with the Strength value.\n"
    "Multiply: multiplies the current weight by the Strength value.\n"
    "Relax: blends the weights of a vertex toward the average of the connected vertices, by the "
    "Strength value.");
constexpr TextLiteral AddText = Loc("MeshTools.EditSkinWeights.Add", "Add");
constexpr TextLiteral ReplaceText = Loc("MeshTools.EditSkinWeights.Replace", "Replace");
constexpr TextLiteral MultiplyText = Loc("MeshTools.EditSkinWeights.Multiply", "Multiply");
constexpr TextLiteral RelaxText = Loc("MeshTools.EditSkinWeights.Relax", "Relax");

constexpr TextLiteral FalloffName =
    Loc("MeshTools.EditSkinWeights.FalloffMode", "Brush Falloff Mode");
constexpr TextLiteral FalloffToolTip =
    Loc("MeshTools.EditSkinWeights.FalloffMode.ToolTip",
        "Surface: falloff is based on the distance along the surface from the brush center to "
        "nearby connected vertices.\n"
        "Volume: falloff is based on the straight-line distance from the brush center to "
        "surrounding vertices.");
constexpr TextLiteral SurfaceText = Loc("MeshTools.EditSkinWeights.Surface", "Surface");
constexpr TextLiteral VolumeText = Loc("MeshTools.EditSkinWeights.Volume", "Volume");

constexpr TextLiteral ColorName = Loc("MeshTools.EditSkinWeights.ColorMode", "Color Mode");
constexpr TextLiteral ColorToolTip =
    Loc("MeshTools.EditSkinWeights.ColorMode.ToolTip",
        "Adjust the weight display in the viewport.\n\n"
        "Greyscale: displays the weights of the current bone from black (0) to white (1).\n"
        "Ramp: displays the weights of the current bone with the colors of the ramp.\n"
        "Bone Colors: displays the weights of all bones, each in the color of the bone.\n"
        "Full Material: displays the materials of the mesh.");
constexpr TextLiteral GreyscaleText = Loc("MeshTools.EditSkinWeights.Greyscale", "Greyscale");
constexpr TextLiteral RampText = Loc("MeshTools.EditSkinWeights.Ramp", "Ramp");
constexpr TextLiteral BoneColorsText = Loc("MeshTools.EditSkinWeights.BoneColors", "Bone Colors");
constexpr TextLiteral FullMaterialText =
    Loc("MeshTools.EditSkinWeights.FullMaterial", "Full Material");

constexpr TextLiteral LinkToolTip =
    Loc("MeshTools.EditSkinWeights.LinkRadius",
        "When linked, the brush radius is shared across all brush modes. When unlinked, each mode "
        "remembers its own radius.");

constexpr ui::VectorImageKey LinkedIcon = ui::VectorImageKey::FromPath("MeshModeling/LinkRadius");
constexpr ui::VectorImageKey UnlinkedIcon =
    ui::VectorImageKey::FromPath("MeshModeling/UnlinkRadius");
constexpr Vec2 LinkIconSize{16.0f, 16.0f};
// UE의 막대와 고리 단추 둘레다.
constexpr Vec4 CellPadding{2.0f, 2.0f, 2.0f, 2.0f};

constexpr StringView LinkTitle = "Link Brush Radius";
// 막대의 필드다(Bar의 차례).
constexpr StringView BarFields[] = {"editingMode", "mode", "falloffMode", "colorMode"};
constexpr StringView BarTags[] = {"EditingBar", "ModeBar", "FalloffBar", "ColorBar"};
constexpr StringView LinkFields[] = {"linksRadius", "radius",   "add",
                                     "replace",     "multiply", "relax"};
constexpr usize LinkFieldCount = sizeof(LinkFields) / sizeof(LinkFields[0]);

void LogRejected(StringView field, const CommandResult& result) noexcept {
    if (!result.IsSuccess()) {
        Log::Warning(LogMeshModelingEditor,
                     "The tool setting {Field} was not changed: {Status} ({Error})", field,
                     CommandStatusName(result.status), ErrorCodeName(result.error));
    }
}

} // namespace edit_skin_weights_layout_file

using namespace edit_skin_weights_layout_file;

EditSkinWeightsLayout::EditSkinWeightsLayout(Allocator& allocator,
                                             SharedPtr<SkeletalMeshModelingLink> link) noexcept
    : link_(allocator, Move(link)), selected_(link_) {
}

EditSkinWeightsLayout::Shape
EditSkinWeightsLayout::ShapeOf(const EditSkinWeightsToolSettings& settings) noexcept {
    return {.editing = settings.editingMode,
            .mode = settings.shownMode,
            .linksRadius = settings.linksRadius,
            .color = settings.colorMode};
}

uint64 EditSkinWeightsLayout::ValueOf(const EditSkinWeightsToolSettings& settings,
                                      Bar bar) noexcept {
    switch (bar) {
    case Bar::Editing:
        return static_cast<uint64>(settings.editingMode);
    case Bar::Falloff:
        return static_cast<uint64>(settings.falloffMode);
    case Bar::Color:
        return static_cast<uint64>(settings.colorMode);
    case Bar::Mode:
        break;
    }

    // Shift를 누르는 동안에는 Relax가 켜져 보인다.
    return static_cast<uint64>(settings.shownMode);
}

Result<void> EditSkinWeightsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    const EditSkinWeightsToolSettings* const settings = link_.Settings();
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    shown_ = ShapeOf(*settings);
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    // 묶음의 차례는 이름을 준 차례다.
    auto added = layout.EditCategory(EditingCategory, InspectorCategoryPriority::Important);
    if (added) {
        added = AddBar(layout, Bar::Editing);
    }

    if (added && shown_.editing == EditSkinWeightsEditingMode::Brush) {
        added = layout.EditCategory(BrushCategory, InspectorCategoryPriority::Important);
        if (added) {
            added = AddBrushRows(layout);
        }
    }

    if (added && shown_.editing == EditSkinWeightsEditingMode::Mesh) {
        added = selected_.Customize(layout);
    }

    if (added) {
        added = layout.EditCategory(DisplayCategory, InspectorCategoryPriority::Important);
    }

    if (added) {
        added = layout.EditCategory(ElementDisplayCategory, InspectorCategoryPriority::Important);
    }

    constexpr StringView Replaced[] = {"editingMode",    "mode",           "falloffMode",
                                       "linksRadius",    "radius",         "add",
                                       "replace",        "multiply",       "relax",
                                       "accumulate",     "colorMode",      "colorRamp",
                                       "element",        "influenceCount", "floodMode",
                                       "addValue",       "replaceValue",   "averageStrength",
                                       "relaxStrength",  "mirrorAxis",     "mirrorDirection",
                                       "pruneThreshold", "clampCount"};
    for (const StringView field : Replaced) {
        if (added) {
            added = layout.HideField(field);
        }
    }

    if (added) {
        added = AddBar(layout, Bar::Color);
    }

    if (added && shown_.color == EditSkinWeightsColor::Ramp) {
        // 띠만 고친다. 바깥 커브는 고르지 못한다.
        added = layout.EditField("colorRamp.asset", InspectorFieldEdit{.hidden = true});
        if (added) {
            added = AddField(layout, DisplayCategory, "ColorRamp", "colorRamp");
        }
    }

    return added;
}

Result<void> EditSkinWeightsLayout::AddBrushRows(InspectorLayoutBuilder& layout) noexcept {
    auto added = AddBar(layout, Bar::Mode);
    if (added) {
        added = AddBar(layout, Bar::Falloff);
    }

    const StringView brush = EditSkinWeightsToolSettings::BrushField(shown_.mode);
    const auto memberOf = [&](StringView member, String& path) noexcept {
        StringBuilder<32> text(layout.GetAllocator());
        auto made = text.TryAppendFormat("{}.{}", brush, member);
        return made ? path.TryAssign(text.View()) : Move(made);
    };
    String path(layout.GetAllocator());
    if (added) {
        added = shown_.linksRadius ? path.TryAssign("radius") : memberOf("radius", path);
    }

    if (added) {
        added = AddField(layout, BrushCategory, "Radius", path.View(),
                         InspectorRowFactory::CreateRaw(this, &EditSkinWeightsLayout::MakeLink));
    }

    if (added) {
        added = memberOf("strength", path);
    }

    if (added) {
        added = AddField(layout, BrushCategory, "Strength", path.View());
    }

    if (added) {
        added = memberOf("falloff", path);
    }

    if (added) {
        added = AddField(layout, BrushCategory, "Falloff", path.View());
    }

    return added && shown_.mode == EditSkinWeightsMode::Relax
               ? AddField(layout, BrushCategory, "Accumulate", "accumulate")
               : Move(added);
}

Result<void> EditSkinWeightsLayout::AddField(InspectorLayoutBuilder& layout, StringView category,
                                             StringView tag, StringView field,
                                             InspectorRowFactory&& afterValue) noexcept {
    InspectorCustomRow row;
    row.tag = tag;
    row.field = field;
    row.makeAfterValue = Move(afterValue);
    return layout.AddCustomRow(category, Move(row));
}

Result<void> EditSkinWeightsLayout::AddBar(InspectorLayoutBuilder& layout, Bar bar) noexcept {
    InspectorCustomRow row;
    row.tag = BarTags[static_cast<usize>(bar)];
    row.name = Text(bar == Bar::Editing   ? EditingName
                    : bar == Bar::Mode    ? ModeName
                    : bar == Bar::Falloff ? FalloffName
                                          : ColorName);
    row.editsTargets = true;
    row.makeWholeRow = InspectorRowFactory::CreateLambda(
        [this, bar](Allocator& allocator) noexcept { return MakeBar(allocator, bar); });
    return layout.AddCustomRow(bar == Bar::Editing ? EditingCategory
                               : bar == Bar::Color ? DisplayCategory
                                                   : BrushCategory,
                               Move(row));
}

ElementResult EditSkinWeightsLayout::MakeBar(Allocator& allocator, Bar bar) noexcept {
    const EditSkinWeightsToolSettings* const settings = link_.Settings();
    if (settings == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    constexpr SkinWeightChoice Editings[] = {
        {static_cast<uint64>(EditSkinWeightsEditingMode::Brush), BrushText},
        {static_cast<uint64>(EditSkinWeightsEditingMode::Mesh), MeshText},
        {static_cast<uint64>(EditSkinWeightsEditingMode::Bones), BonesText}};
    constexpr SkinWeightChoice Modes[] = {
        {static_cast<uint64>(EditSkinWeightsMode::Add), AddText},
        {static_cast<uint64>(EditSkinWeightsMode::Replace), ReplaceText},
        {static_cast<uint64>(EditSkinWeightsMode::Multiply), MultiplyText},
        {static_cast<uint64>(EditSkinWeightsMode::Relax), RelaxText}};
    constexpr SkinWeightChoice Falloffs[] = {
        {static_cast<uint64>(EditSkinWeightsFalloff::Surface), SurfaceText},
        {static_cast<uint64>(EditSkinWeightsFalloff::Volume), VolumeText}};
    constexpr SkinWeightChoice Colors[] = {
        {static_cast<uint64>(EditSkinWeightsColor::Greyscale), GreyscaleText},
        {static_cast<uint64>(EditSkinWeightsColor::Ramp), RampText},
        {static_cast<uint64>(EditSkinWeightsColor::BoneColors), BoneColorsText},
        {static_cast<uint64>(EditSkinWeightsColor::FullMaterial), FullMaterialText}};
    Span<const SkinWeightChoice> choices = Editings;
    TextLiteral toolTip = EditingToolTip;
    switch (bar) {
    case Bar::Mode:
        choices = Modes;
        toolTip = ModeToolTip;
        break;
    case Bar::Falloff:
        choices = Falloffs;
        toolTip = FalloffToolTip;
        break;
    case Bar::Color:
        choices = Colors;
        toolTip = ColorToolTip;
        break;
    case Bar::Editing:
        break;
    }

    auto control =
        MakeSkinWeightBar(allocator, rowUi_, choices, toolTip, ValueOf(*settings, bar),
                          Delegate<void(uint64)>::CreateLambda(
                              [this, bar](uint64 value) noexcept { Choose(bar, value); }));
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!control || !frame) {
        return ElementResult::Failure(!control ? control.Error() : frame.Error());
    }

    auto ready = frame.Value()->SetPadding(CellPadding);
    if (ready) {
        ready = frame.Value()->TryAddChild(control.Value());
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    // UE는 색의 막대만 가운데에 제 폭으로 두고, 나머지는 폭을 채운다.
    frame.Value()->SetContentAlignment(bar == Bar::Color ? ui::StackAlignment::Center
                                                         : ui::StackAlignment::Fill,
                                       ui::StackAlignment::Center);
    bars_[static_cast<usize>(bar)] = WeakPtr<ui::SegmentedControl>(control.Value());
    return ElementResult::Success(SharedPtr<ui::Element>(Move(frame.Value())));
}

ElementResult EditSkinWeightsLayout::MakeLink(Allocator& allocator) noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!icon || !check || !frame) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    // 바꾸면 행을 다시 지으므로 그림은 지을 때의 것이면 된다.
    icon.Value()->SetDesiredSize(LinkIconSize);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = icon.Value()->SetStyleBrush(ui::StyleBrush::Svg(
        shown_.linksRadius ? LinkedIcon : UnlinkedIcon, LinkIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = check.Value()->SetThemeCheckBoxStyle(ui::ToggleButtonCheckBoxStyleName,
                                                     ui::DefaultToggleButtonCheckBoxStyle);
    }

    if (ready) {
        ready = check.Value()->SetState(shown_.linksRadius ? ui::CheckState::Checked
                                                           : ui::CheckState::Unchecked);
    }

    if (ready) {
        ready = check.Value()->TryAddChild(icon.Value());
    }

    if (ready) {
        ready =
            check.Value()->SetAccessibility(Text(LinkToolTip), {}, ui::AccessibleBehavior::Custom,
                                            ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*check.Value(), allocator, rowUi_.shaper, Text(LinkToolTip));
    }

    if (ready) {
        ready = frame.Value()->SetPadding(CellPadding);
    }

    if (ready) {
        ready = frame.Value()->TryAddChild(check.Value());
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [this](ui::CheckState state) noexcept { SetLinked(state == ui::CheckState::Checked); }));
    return ElementResult::Success(SharedPtr<ui::Element>(Move(frame.Value())));
}

void EditSkinWeightsLayout::Follow() noexcept {
    const EditSkinWeightsToolSettings* const settings = link_.Settings();
    if (settings == nullptr) {
        return;
    }

    if (!(ShapeOf(*settings) == shown_)) {
        refresh_.Request();
    }

    for (usize index = 0; index < BarCount; ++index) {
        const SharedPtr<ui::SegmentedControl> bar = bars_[index].Lock();
        const uint64 value = ValueOf(*settings, static_cast<Bar>(index));
        if (bar && !bar->HasValue(value)) {
            // 있는 값 하나라 실패하지 않는다.
            (void)bar->SetValues(Span<const uint64>(&value, 1));
        }
    }

    if (settings->editingMode == EditSkinWeightsEditingMode::Mesh) {
        selected_.Follow();
    }
}

void EditSkinWeightsLayout::Choose(Bar bar, uint64 value) noexcept {
    if (link_.Settings() == nullptr) {
        return;
    }

    const TypeId type = bar == Bar::Editing   ? TypeIdOf<EditSkinWeightsEditingMode>()
                        : bar == Bar::Mode    ? TypeIdOf<EditSkinWeightsMode>()
                        : bar == Bar::Falloff ? TypeIdOf<EditSkinWeightsFalloff>()
                                              : TypeIdOf<EditSkinWeightsColor>();
    link_.SetEnum(BarFields[static_cast<usize>(bar)], type, value);
    Follow();
    // 붓의 키를 도구가 받게 한다.
    link_.Link().modeling->Editing().FocusViewport();
}

void EditSkinWeightsLayout::SetLinked(bool linked) noexcept {
    if (link_.Settings() == nullptr) {
        return;
    }

    MeshEditorHost& host = link_.Link().modeling->Host();
    const TransactionHistory& history = host.Document().History();
    const ObjectHandle targets[] = {link_.Link().modeling->Editing().Session().Settings()};
    // 반지름을 옮겨 담으므로 여러 필드가 함께 바뀐다.
    Guid fields[LinkFieldCount];
    for (usize index = 0; index < LinkFieldCount; ++index) {
        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(history.Registry(), history.Access(), targets[0],
                                            LinkFields[index], path);
            !parsed) {
            Log::Warning(LogMeshModelingEditor, "The tool setting {Field} was not found: {Error}",
                         LinkFields[index], ErrorCodeName(parsed.Error()));
            return;
        }

        fields[index] = path.steps[0].fieldId;
    }

    LogRejected(LinkFields[0], host.Commands().EditFields(
                                   {.document = host.Document().Id()}, targets, fields,
                                   Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                                       [this, linked](ObjectHandle, uint32) noexcept {
                                           EditSkinWeightsToolSettings* const settings =
                                               link_.Settings();
                                           if (settings == nullptr) {
                                               return Result<bool>::Failure(ErrorCode::NotReady);
                                           }

                                           settings->SetRadiusLinked(linked);
                                           return Result<bool>::Success(true);
                                       }),
                                   LinkTitle));
    Follow();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
