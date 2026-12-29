#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceDetails.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceStandIn.h"
#include "../MaterialEditorCVars.h"
#include "../Parameters/MaterialParameterList.h"
#include "MaterialInstanceDetailsRows.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceRow.h"
#include "MaterialInstanceRowLabel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <Localization/Loc.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/PropertyGrid/PropertyGridCustomFilter.h>
#include <UiCore/ColorRef.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 속성 객체(MaterialInstanceObject)의 분류다.
constexpr StringView ParameterCategory = "Parameter Groups";
constexpr StringView GeneralCategory = "General";
constexpr StringView PreviewCategory = "Previewing";
constexpr StringView PostProcessCategory = "Post Process Overrides";
// 함수 인스턴스의 속성이다. General로 보인다.
constexpr StringView FunctionCategory = "Function";

constexpr StringView MissingParentTag = "Parent";
constexpr StringView UnknownOverridesTag = "Unused";
constexpr StringView SaveInstancesTag = "Save";
constexpr StringView UsageTag = "Usage";
constexpr StringView SceneInputsTag = "SceneTextureInputs";
constexpr StringView SceneOutputTag = "SceneTextureOutput";

constexpr TextLiteral ParameterCategoryText =
    Loc("MaterialEditor.Instance.ParameterGroups", "Parameter Groups");
constexpr TextLiteral PostProcessCategoryText =
    Loc("MaterialEditor.Instance.PostProcessOverrides", "Post Process Overrides");
constexpr TextLiteral InstanceEmptyText =
    Loc("MaterialEditor.Instance.Empty", "The material instance has nothing to show.");
constexpr TextLiteral FunctionInstanceEmptyText = Loc(
    "MaterialEditor.FunctionInstance.Empty", "The material function instance has nothing to show.");
constexpr TextLiteral NoLayersText =
    Loc("MaterialEditor.Layers.Empty",
        "Add a Material Attribute Layers parameter to the material to see its layers here.");
constexpr TextLiteral GeneralCategoryText =
    Loc("MaterialEditor.FunctionInstance.General", "General");
constexpr TextLiteral InstanceFoundInText =
    Loc("MaterialEditor.Instance.FoundIn", "Found in: {Path}");
constexpr TextLiteral InstanceCalledText =
    Loc("MaterialEditor.Instance.Called", "{Place}\nCalled through: {Calls}",
        {.note = "Calls is the chain of material functions that leads to the parameter"});
constexpr TextLiteral InstanceDescribedText =
    Loc("MaterialEditor.Instance.Described", "{Description}\n{Place}");
constexpr TextLiteral MissingParentText =
    Loc("MaterialEditor.Instance.ParentMissing", "The parent material is missing.");
constexpr TextLiteral MissingFunctionParentText =
    Loc("MaterialEditor.FunctionInstance.ParentMissing", "The parent function is missing.");
constexpr TextLiteral UnreadableParentText =
    Loc("MaterialEditor.Instance.ParentUnreadable",
        "The parameters of the parent could not be read ({Error}).");
constexpr TextLiteral UnknownOverridesText =
    Loc("MaterialEditor.Instance.UnusedOverrides",
        "{Count, plural, one {# override is} other {# overrides are}} not used by the parent.");
constexpr TextLiteral RemoveOverridesText = Loc("MaterialEditor.Instance.RemoveUnused", "Remove");
constexpr TextLiteral RemoveOverridesToolTip =
    Loc("MaterialEditor.Instance.RemoveUnusedToolTip",
        "Removes the values of parameters that the parent no longer has");
constexpr TextLiteral SaveInstancesText =
    Loc("MaterialEditor.Instance.SaveInstances", "Save Instances");
constexpr TextLiteral SaveSiblingText = Loc("MaterialEditor.Instance.SaveSibling", "Save Sibling");
constexpr TextLiteral SaveSiblingToolTip =
    Loc("MaterialEditor.Instance.SaveSiblingToolTip", "Save to Sibling Instance");
constexpr TextLiteral SaveChildText = Loc("MaterialEditor.Instance.SaveChild", "Save Child");
constexpr TextLiteral SaveChildToolTip =
    Loc("MaterialEditor.Instance.SaveChildToolTip", "Save to Child Instance");
constexpr TextLiteral EnableAllText =
    Loc("MaterialEditor.Instance.EnableAll", "Enable All Parameters");
constexpr TextLiteral EnableAllToolTip =
    Loc("MaterialEditor.Instance.EnableAllToolTip", "Enable All Parameters in group");
constexpr TextLiteral DisableAllText =
    Loc("MaterialEditor.Instance.DisableAll", "Disable All Parameters");
constexpr TextLiteral DisableAllToolTip =
    Loc("MaterialEditor.Instance.DisableAllToolTip", "Disable All Parameters in group");
constexpr TextLiteral ShowOnlyOverriddenText =
    Loc("MaterialEditor.Instance.ShowOnlyOverridden", "Show Only Overridden Parameters");
constexpr TextLiteral UsageGroupText =
    Loc("MaterialEditor.Instance.UsageFlagOverrides", "Usage Flag Overrides");
constexpr TextLiteral SceneInputsText =
    Loc("MaterialEditor.Instance.SceneTextureInputs", "User Scene Texture Inputs");
constexpr TextLiteral SceneOutputText =
    Loc("MaterialEditor.Instance.SceneTextureOutput", "User Scene Texture Output");

// undo 이름이다.
constexpr StringView EnableAllTitle = "Enable All Parameters";
constexpr StringView DisableAllTitle = "Disable All Parameters";

// 이름 없는 묶음의 이름이다.
struct DefaultGroupName {
    MaterialParameterDefaultGroup group;
    TextLiteral name;
};

constexpr DefaultGroupName DefaultGroupNames[] = {
    {MaterialParameterDefaultGroup::DoubleVector,
     Loc("MaterialEditor.Instance.DoubleVectorValues", "Double Vector Parameter Values")},
    {MaterialParameterDefaultGroup::Font,
     Loc("MaterialEditor.Instance.FontValues", "Font Parameter Values")},
    {MaterialParameterDefaultGroup::ParameterCollection,
     Loc("MaterialEditor.Instance.CollectionValues", "Parameter Collection Values")},
    {MaterialParameterDefaultGroup::Scalar,
     Loc("MaterialEditor.Instance.ScalarValues", "Scalar Parameter Values")},
    {MaterialParameterDefaultGroup::StaticComponentMask,
     Loc("MaterialEditor.Instance.MaskValues", "Static Component Mask Parameter Values")},
    {MaterialParameterDefaultGroup::StaticEnum,
     Loc("MaterialEditor.Instance.EnumValues", "Static Enum Parameter Values")},
    {MaterialParameterDefaultGroup::StaticSwitch,
     Loc("MaterialEditor.Instance.SwitchValues", "Static Switch Parameter Values")},
    {MaterialParameterDefaultGroup::Texture,
     Loc("MaterialEditor.Instance.TextureValues", "Texture Parameter Values")},
    {MaterialParameterDefaultGroup::Vector,
     Loc("MaterialEditor.Instance.VectorValues", "Vector Parameter Values")},
};

// 사용 대상의 이름이다. 표에 없는 정점 입력은 제 이름으로 보인다.
struct UsageName {
    StringView vertexInput;
    TextLiteral name;
};

constexpr UsageName UsageNames[] = {
    {material::StaticMeshVertexInputName, Loc("MaterialEditor.Usage.StaticMesh", "Static Mesh")},
    {material::SkinnedMeshVertexInputName,
     Loc("MaterialEditor.Usage.SkeletalMesh", "Skeletal Mesh")},
    {material::SkinnedMeshMorphVertexInputName,
     Loc("MaterialEditor.Usage.MorphTargets", "Morph Targets")},
    {material::SkinnedMeshClothVertexInputName, Loc("MaterialEditor.Usage.Clothing", "Clothing")},
    {material::SplineMeshVertexInputName, Loc("MaterialEditor.Usage.SplineMesh", "Spline Mesh")},
    {material::TerrainVertexInputName, Loc("MaterialEditor.Usage.Terrain", "Terrain")},
    {material::PlumeSpriteVertexInputName,
     Loc("MaterialEditor.Usage.PlumeSprites", "Plume Sprites")},
    {material::PlumeRibbonVertexInputName,
     Loc("MaterialEditor.Usage.PlumeRibbons", "Plume Ribbons")},
    {material::PlumeMeshVertexInputName,
     Loc("MaterialEditor.Usage.PlumeMeshes", "Plume Mesh Particles")},
    {material::RenderTargetQuadVertexInputName,
     Loc("MaterialEditor.Usage.RenderTarget", "Render Target")},
};

constexpr StringView InstanceChannelNames[MaterialInstanceChannelCount] = {"R", "G", "B", "A"};

constexpr usize InstanceTagBytes = 192;
// 단추 둘레의 여백이다(UE와 같다).
constexpr float InstanceButtonPadding = 2.0f;

constexpr TextLiteral LayerParametersText =
    Loc("MaterialEditor.Layers.LayerParameters", "Layer Parameters");
constexpr TextLiteral BlendParametersText =
    Loc("MaterialEditor.Layers.BlendParameters", "Blend Parameters");

Text GroupText(const MaterialInstanceGroup& group) noexcept {
    if (group.slot) {
        return Text(*group.slot == material::ParameterScopeKind::Layer ? LayerParametersText
                                                                       : BlendParametersText);
    }

    if (!group.name.IsEmpty()) {
        return Text::FromValue(group.name.View());
    }

    for (const DefaultGroupName& entry : DefaultGroupNames) {
        if (entry.group == group.defaultGroup) {
            return Text(entry.name);
        }
    }

    return Text(ParameterCategoryText);
}

Text UsageText(StringView vertexInput) noexcept {
    for (const UsageName& entry : UsageNames) {
        if (entry.vertexInput == vertexInput) {
            return Text(entry.name);
        }
    }

    return Text::FromValue(vertexInput);
}

// 파라미터 하나를 가리키는 줄 이름이다. 이름을 바꿔도 펼침이 남게 키로 만든다.
Result<void> AppendParameterTag(const material::ParameterKey& key,
                                StringBuilderBase& out) noexcept {
    Result<void> built = out.TryAppendFormat("{}.{}.{}.{}", key.ownerAssetId, key.parameterId,
                                             static_cast<uint32>(key.scope.kind), key.scope.layer);
    for (usize index = 0; built && index < key.scope.callPath.Size(); ++index) {
        built = out.TryAppendFormat(".{}", key.scope.callPath[index]);
    }

    return built;
}

// 이름 아래에 적는 채널의 이름이다("R: Roughness"). 이름이 없으면 비어 있다.
Result<Text> MakeChannelNote(Allocator& allocator, const MaterialInstanceRowLabel& label) noexcept {
    StringBuilder<InstanceTagBytes> note(allocator);
    for (usize channel = 0; channel < MaterialInstanceChannelCount; ++channel) {
        const StringView name = label.channels[channel].View();
        if (name.IsEmpty()) {
            continue;
        }

        if (auto added = note.TryAppendFormat("{}{}: {}", note.View().IsEmpty() ? "" : "\n",
                                              InstanceChannelNames[channel], name);
            !added) {
            return Result<Text>::Failure(added.Error());
        }
    }

    return Result<Text>::Success(note.View().IsEmpty() ? Text() : Text::FromValue(note.View()));
}

} // namespace

MaterialInstanceDetails::MaterialInstanceDetails(Allocator& allocator) noexcept
    : allocator_(allocator), groups_(allocator), shown_(allocator), openedLayers_(allocator),
      textures_(allocator) {
}

MaterialInstanceDetails::~MaterialInstanceDetails() noexcept {
    Stop();
}

Result<void> MaterialInstanceDetails::Start(MaterialInstanceDetailsArgs&& args) noexcept {
    if (args_.editing != nullptr || args.editing == nullptr || args.packages == nullptr ||
        args.catalog == nullptr || !args.makeDetails.IsBound() || !args.details.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 내용이 이 객체보다 오래 살 수 있어 배치도 약하게 잡는다.
    layouts_[0] = {.type = ObjectTypeIdOf<MaterialInstanceObject>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateLambda(
                       [weak = WeakFromThis()](InspectorLayoutBuilder& layout) noexcept {
                           const SharedPtr<MaterialInstanceDetails> details = weak.Lock();
                           return details ? details->BuildLayout(layout) : Result<void>::Success();
                       })};
    AssetDetailsArgs details = args.details;
    details.object = {};
    details.instanceLayouts = Span<const InspectorInstanceLayout>(layouts_, 1);
    isFunction_ = args.editing->StandIn() != nullptr;
    details.emptyText = args.view == MaterialInstanceDetailsView::Layers ? NoLayersText
                        : isFunction_                                    ? FunctionInstanceEmptyText
                                                                         : InstanceEmptyText;
    if (!args.editing->EditsOnlyLayers()) {
        auto filter = MakeCustomFilter();
        if (!filter) {
            return Result<void>::Failure(filter.Error());
        }

        details.customFilter = Move(filter.Value());
    }

    auto content = args.makeDetails.Execute(details);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    content_ = Move(content.Value());
    args_ = Move(args);
    MaterialInstanceEditing& editing = *args_.editing;
    editing.SetShowInherited(!args_.filter.onlyOverridden);
    Result<void> shown = Result<void>::Failure(ErrorCode::Unsupported);
    if (content_.retarget.IsBound()) {
        const ObjectHandle settings = editing.Settings();
        shown = content_.retarget.Execute({.document = &editing.Document(),
                                           .commands = &editing.Commands(),
                                           .objects = Span<const ObjectHandle>(&settings, 1),
                                           .defaults = &editing});
    }

    if (!shown) {
        Stop();
        content_ = {};
        return shown;
    }

    seenRevision_ = editing.Document().Revision();
    return Result<void>::Success();
}

Result<SharedPtr<ui::PropertyGridCustomFilter>>
MaterialInstanceDetails::MakeCustomFilter() noexcept {
    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    return SharedPtr<ui::PropertyGridCustomFilter>::TryMake(
        allocator_,
        ui::PropertyGridCustomFilter{
            .label = Text(ShowOnlyOverriddenText),
            .isActive = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
                return self && self->args_.filter.onlyOverridden;
            }),
            .toggle = Delegate<void()>::CreateLambda([weak]() noexcept {
                const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
                if (!self || self->args_.editing == nullptr) {
                    return;
                }

                MaterialInstanceFilter filter = self->args_.filter;
                filter.onlyOverridden = !filter.onlyOverridden;
                self->SetFilter(filter);
                self->args_.onOnlyOverriddenChanged.ExecuteIfBound(filter.onlyOverridden);
            })});
}

void MaterialInstanceDetails::NoteRowsChanged() noexcept {
    // 앞의 번호는 다른 줄을 가리킨다.
    groups_.Clear();
    refresh_.Request();
}

void MaterialInstanceDetails::Stop() noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    content_.retarget = {};
    if (content_.release.IsBound()) {
        Delegate<void()> release = Move(content_.release);
        release.Execute();
    }

    groups_.Clear();
    openedLayers_.Clear();
    refresh_ = {};
    rowUi_ = {};
    args_ = {};
}

void MaterialInstanceDetails::SetFilter(const MaterialInstanceFilter& filter) noexcept {
    if (args_.editing == nullptr || args_.filter == filter) {
        return;
    }

    args_.filter = filter;
    args_.editing->SetShowInherited(!filter.onlyOverridden);
    refresh_.Request();
}

void MaterialInstanceDetails::Update() noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    const uint64 revision = args_.editing->Document().Revision();
    const bool checksTextures = ChecksMaterialInstanceTextures();
    if (revision == seenRevision_ && checksTextures == checkedTextures_ &&
        IsReadOnly() == shown_.isReadOnly && AreLayersReadOnly() == shown_.areLayersReadOnly &&
        !textures_.HasChanges(*args_.packages)) {
        return;
    }

    ShownState now(allocator_);
    if (auto read = ReadShownState(now); !read) {
        // 다음 프레임에 다시 본다.
        return;
    }

    seenRevision_ = revision;
    checkedTextures_ = checksTextures;
    bool isSame = now.rows.Size() == shown_.rows.Size() &&
                  now.unknownOverrides == shown_.unknownOverrides && now.error == shown_.error &&
                  now.hasParent == shown_.hasParent && now.isReadOnly == shown_.isReadOnly &&
                  now.areLayersReadOnly == shown_.areLayersReadOnly;
    for (usize index = 0; isSame && index < now.rows.Size(); ++index) {
        isSame =
            now.rows[index] == shown_.rows[index] && now.findings[index] == shown_.findings[index];
    }

    if (!isSame) {
        refresh_.Request();
    }
}

Result<void> MaterialInstanceDetails::BuildLayout(InspectorLayoutBuilder& layout) noexcept {
    if (args_.editing == nullptr) {
        return Result<void>::Success();
    }

    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    ShownState shown(allocator_);
    Array<MaterialInstanceRowLabel> labels(allocator_);
    Result<void> built = ReadShownState(shown);
    if (built) {
        built = DescribeMaterialInstanceRows(*args_.packages, *args_.catalog, args_.editing->Rows(),
                                             labels);
    }

    if (!built) {
        return built;
    }

    shown_ = Move(shown);
    return args_.view == MaterialInstanceDetailsView::Layers
               ? BuildLayers(layout, labels.View())
               : BuildParameters(layout, labels.View());
}

Result<void>
MaterialInstanceDetails::BuildParameters(InspectorLayoutBuilder& layout,
                                         Span<const MaterialInstanceRowLabel> labels) noexcept {
    // 없는 분류의 순서를 정해도 된다.
    const StringView order[] = {ParameterCategory, FunctionCategory, GeneralCategory,
                                PreviewCategory, PostProcessCategory};
    Result<void> built = layout.SortCategories(order);
    if (built && isFunction_) {
        built = HideMaterialProperties(layout);
    }

    if (built) {
        built = layout.EditCategory(ParameterCategory, InspectorCategoryPriority::Default,
                                    Text(ParameterCategoryText));
    }

    if (built && !isFunction_) {
        built = layout.EditCategory(PostProcessCategory, InspectorCategoryPriority::Default,
                                    Text(PostProcessCategoryText));
    }

    if (built && !isFunction_) {
        built = layout.SetInitiallyCollapsed(PostProcessCategory);
    }

    if (built) {
        built = BuildMaterialInstanceGroups(args_.editing->Rows(), groups_);
    }

    if (built) {
        // 파라미터 뒤의 줄과 묶음이 들어갈 자리를 남긴다(까닭, 남은 override, 저장과 사용 대상,
        // scene texture).
        constexpr usize TrailingRows = 3;
        constexpr usize OtherGroups = 2;
        usize others = TrailingRows;
        for (const MaterialInstanceRow& row : args_.editing->Rows()) {
            others += row.kind == MaterialInstanceRowKind::Parameter ? 0 : 1;
        }

        GroupRoom room{.rows =
                           others < InspectorMaxCustomRows ? InspectorMaxCustomRows - others : 0,
                       .groups = InspectorMaxCustomGroups - OtherGroups};
        built = AddGroups(layout, labels, {.category = ParameterCategory}, room);
    }

    if (built) {
        built = AddTrailingRows(layout);
    }

    if (built) {
        built = AddUsageGroup(layout);
    }

    if (built) {
        built = AddSceneTextures(layout);
    }

    return built;
}

Result<void>
MaterialInstanceDetails::HideMaterialProperties(InspectorLayoutBuilder& layout) noexcept {
    // 함수는 머티리얼 속성을 갖지 않는다. 부모 함수만 General로 보인다(UE).
    Result<void> hidden = layout.HideCategory(GeneralCategory);
    if (hidden) {
        hidden = layout.HideCategory(PostProcessCategory);
    }

    if (!hidden) {
        return hidden;
    }

    return layout.EditCategory(FunctionCategory, InspectorCategoryPriority::Default,
                               Text(GeneralCategoryText));
}

Result<void> MaterialInstanceDetails::AddGroups(InspectorLayoutBuilder& layout,
                                                Span<const MaterialInstanceRowLabel> labels,
                                                const GroupPlace& place, GroupRoom& room) noexcept {
    Array<usize> rows(allocator_);
    for (usize group = place.first; group < groups_.Size() && !room.isFull; ++group) {
        rows.Clear();
        if (auto collected = CollectMaterialInstanceGroupRows(groups_.View(), group, rows);
            !collected) {
            return collected;
        }

        if (!AnyShown(rows.View())) {
            continue;
        }

        if (room.rows == 0 || room.groups == 0) {
            room.isFull = true;
            Log::Warning(LogEditorMaterial,
                         "The material instance has more parameters than the details can show");
            break;
        }

        if (auto added = AddGroup(layout, labels, place, group, room); !added) {
            return added;
        }

        --room.groups;
    }

    return Result<void>::Success();
}

Result<void> MaterialInstanceDetails::AddGroup(InspectorLayoutBuilder& layout,
                                               Span<const MaterialInstanceRowLabel> labels,
                                               const GroupPlace& place, usize group,
                                               GroupRoom& room) noexcept {
    const MaterialInstanceGroup& source = groups_[group];
    RowBatch batch(allocator_);
    if (auto reserved = batch.Reserve(source.rows.Size()); !reserved) {
        return reserved;
    }

    for (const usize row : source.rows) {
        if (room.rows == 0 || !IsShown(row)) {
            continue;
        }

        if (auto added = AppendParameterRow(row, labels[row], batch); !added) {
            return added;
        }

        --room.rows;
    }

    InspectorRowMenuItem menu[2];
    for (usize index = 0; index < 2; ++index) {
        const bool isOn = index == 0;
        menu[index].label = Text(isOn ? EnableAllText : DisableAllText);
        menu[index].toolTip = Text(isOn ? EnableAllToolTip : DisableAllToolTip);
        menu[index].execute =
            Delegate<void()>::CreateLambda([weak = WeakFromThis(), group, isOn]() noexcept {
                if (const SharedPtr<MaterialInstanceDetails> self = weak.Lock()) {
                    self->SetGroupOverridden(group, isOn);
                }
            });
        menu[index].enabled = Delegate<bool()>::CreateLambda([weak = WeakFromThis()]() noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self && !self->IsReadOnly();
        });
    }

    InspectorCustomGroup made;
    made.tag = source.tag.View();
    made.parent = source.parent == IndexNone ? place.outer : groups_[source.parent].tag.View();
    made.name = GroupText(source);
    made.filterText = made.name.Clone();
    const bool hasOverrides = !args_.editing->EditsOnlyLayers();
    if (hasOverrides) {
        made.menuItems = menu;
    }

    if (args_.platform.writeClipboardText != nullptr) {
        made.copy = Delegate<void()>::CreateLambda([weak = WeakFromThis(), group]() noexcept {
            if (const SharedPtr<MaterialInstanceDetails> self = weak.Lock()) {
                self->CopyGroup(group);
            }
        });
    }

    if (hasOverrides && args_.platform.readClipboardText != nullptr) {
        made.paste = Delegate<void()>::CreateLambda([weak = WeakFromThis(), group]() noexcept {
            if (const SharedPtr<MaterialInstanceDetails> self = weak.Lock()) {
                self->PasteGroup(group);
            }
        });
        made.canPaste = Delegate<bool()>::CreateLambda([weak = WeakFromThis()]() noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self && self->CanPaste();
        });
    }

    made.rows = batch.rows.View();
    return layout.AddCustomGroup(place.category, Move(made));
}

Result<void> MaterialInstanceDetails::AppendParameterRow(usize row,
                                                         const MaterialInstanceRowLabel& label,
                                                         RowBatch& batch) noexcept {
    const MaterialInstanceRow& source = args_.editing->Rows()[row];
    StringBuilder<InstanceTagBytes> tag(allocator_);
    if (auto named = AppendParameterTag(source.parameter.key, tag); !named) {
        return named;
    }

    auto added = batch.Add(tag.View(), MaterialInstanceCellField(source.cell),
                           args_.editing->RowObject(row));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    InspectorCustomRow& made = *added.Value();
    made.name = Text::FromValue(label.name.View());
    made.filterText = made.name.Clone();
    made.toolTip = MakeToolTip(source, label);
    made.slider = label.slider;
    made.subdued = !source.parameter.isVisible;
    made.hidesToggle = args_.editing->EditsOnlyLayers();
    if (IsInHiddenLayer(source)) {
        made.enabled = Delegate<bool()>::CreateLambda([]() noexcept { return false; });
    }

    switch (source.cell) {
    case MaterialInstanceCell::Color: {
        Span<Text> names = batch.parts.Last().childNames;
        for (usize channel = 0; channel < MaterialInstanceChannelCount; ++channel) {
            const StringView name = label.channels[channel].View();
            names[channel] = name.IsEmpty() ? Text() : Text::FromValue(name);
        }

        made.childNames = names;
        break;
    }
    case MaterialInstanceCell::Texture: {
        auto note = MakeChannelNote(allocator_, label);
        if (!note) {
            return Result<void>::Failure(note.Error());
        }

        made.nameNote = Move(note.Value());
        const MaterialTextureFinding& finding = shown_.findings[row];
        if (finding.problem != MaterialTextureProblem::None) {
            made.nameWarning = DescribeMaterialTextureFinding(finding);
            made.nameWarningIsError = finding.IsError();
            // 줄에서는 잘릴 수 있다.
            made.toolTip = Text::Format(
                Text(InstanceDescribedText),
                {{"Description", made.nameWarning.Clone()}, {"Place", Move(made.toolTip)}});
        }

        break;
    }
    case MaterialInstanceCell::Curve:
        made.acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(
            [weak = WeakFromThis(), row](AssetId curve) noexcept {
                const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
                return self && self->AcceptsCurve(row, curve);
            });
        break;
    default:
        break;
    }

    return Result<void>::Success();
}

Text MaterialInstanceDetails::MakeToolTip(const MaterialInstanceRow& row,
                                          const MaterialInstanceRowLabel& label) const noexcept {
    String path(allocator_);
    const AssetId owner = row.parameter.key.ownerAssetId;
    if (!args_.readPath.IsBound() || !args_.readPath.Execute(owner, path)) {
        // 경로를 모르면 id라도 보인다.
        StringBuilder<InstanceTagBytes> id(allocator_);
        (void)id.TryAppendFormat("{}", owner);
        (void)path.TryAssign(id.View());
    }

    Text text = Text::Format(Text(InstanceFoundInText), {{"Path", Text::FromValue(path.View())}});
    if (!label.calls.IsEmpty()) {
        text =
            Text::Format(Text(InstanceCalledText),
                         {{"Place", Move(text)}, {"Calls", Text::FromValue(label.calls.View())}});
    }

    if (!label.description.IsEmpty()) {
        text = Text::Format(
            Text(InstanceDescribedText),
            {{"Description", Text::FromValue(label.description.View())}, {"Place", Move(text)}});
    }

    return text;
}

Text MaterialInstanceDetails::ParentProblemText() const noexcept {
    if (shown_.error == ErrorCode::NotFound) {
        return Text(isFunction_ ? MissingFunctionParentText : MissingParentText);
    }

    return Text::Format(Text(UnreadableParentText),
                        {{"Error", Text::FromValue(ErrorCodeName(shown_.error))}});
}

Result<void> MaterialInstanceDetails::AddTrailingRows(InspectorLayoutBuilder& layout) noexcept {
    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    if (shown_.error != ErrorCode::None) {
        InspectorCustomRow row;
        row.tag = MissingParentTag;
        row.name = ParentProblemText();
        row.filterText = row.name.Clone();
        row.makeWholeRow = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            if (!self) {
                return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
            }

            return self->MakeMessage(allocator, self->ParentProblemText(), true);
        });
        if (auto added = layout.AddCustomRow(ParameterCategory, Move(row)); !added) {
            return added;
        }
    }

    if (shown_.unknownOverrides > 0) {
        InspectorCustomRow row;
        row.tag = UnknownOverridesTag;
        row.name = Text::Format(Text(UnknownOverridesText),
                                {{"Count", static_cast<uint64>(shown_.unknownOverrides)}});
        row.filterText = row.name.Clone();
        row.makeWholeRow = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self ? self->MakeUnknownRow(allocator)
                        : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
        if (auto added = layout.AddCustomRow(ParameterCategory, Move(row)); !added) {
            return added;
        }
    }

    InspectorCustomRow row;
    row.tag = SaveInstancesTag;
    row.name = Text(SaveInstancesText);
    row.filterText = Text(SaveInstancesText);
    row.makeWholeRow = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
        return self ? self->MakeSaveRow(allocator)
                    : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return layout.AddCustomRow(ParameterCategory, Move(row));
}

Result<void> MaterialInstanceDetails::AddUsageGroup(InspectorLayoutBuilder& layout) noexcept {
    const Span<const MaterialInstanceRow> rows = args_.editing->Rows();
    NamePool& names = *args_.packages->Registry().Names();
    RowBatch batch(allocator_);
    if (auto reserved = batch.Reserve(rows.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].kind != MaterialInstanceRowKind::VertexInput || !IsShown(index)) {
            continue;
        }

        const auto name = names.Acquire(rows[index].key);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        StringBuilder<InstanceTagBytes> tag(allocator_);
        if (auto built = AppendEscapedMaterialName(tag, name.Value().View()); !built) {
            return built;
        }

        auto added = batch.Add(tag.View(), MaterialInstanceCellField(rows[index].cell),
                               args_.editing->RowObject(index));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->name = UsageText(name.Value().View());
        added.Value()->filterText = added.Value()->name.Clone();
    }

    if (batch.rows.IsEmpty()) {
        return Result<void>::Success();
    }

    InspectorCustomGroup group;
    group.tag = UsageTag;
    group.name = Text(UsageGroupText);
    group.filterText = Text(UsageGroupText);
    group.initiallyCollapsed = true;
    group.afterFields = true;
    group.rows = batch.rows.View();
    return layout.AddCustomGroup(GeneralCategory, Move(group));
}

Result<void> MaterialInstanceDetails::AddSceneTextures(InspectorLayoutBuilder& layout) noexcept {
    const Span<const MaterialInstanceRow> rows = args_.editing->Rows();
    NamePool& names = *args_.packages->Registry().Names();
    RowBatch inputs(allocator_);
    RowBatch output(allocator_);
    Result<void> reserved = inputs.Reserve(rows.Size());
    if (reserved) {
        reserved = output.Reserve(1);
    }

    if (!reserved) {
        return reserved;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        const MaterialInstanceRow& row = rows[index];
        if (row.kind != MaterialInstanceRowKind::SceneTexture || !IsShown(index)) {
            continue;
        }

        const StringView field = MaterialInstanceCellField(row.cell);
        const ObjectHandle object = args_.editing->RowObject(index);
        if (row.key.IsNone()) {
            auto added = output.Add(SceneOutputTag, field, object);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            added.Value()->name = Text(SceneOutputText);
            added.Value()->filterText = Text(SceneOutputText);
            added.Value()->afterFields = true;
            continue;
        }

        const auto name = names.Acquire(row.key);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        StringBuilder<InstanceTagBytes> tag(allocator_);
        if (auto built = AppendEscapedMaterialName(tag, name.Value().View()); !built) {
            return built;
        }

        auto added = inputs.Add(tag.View(), field, object);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->name = Text::FromValue(name.Value().View());
        added.Value()->filterText = added.Value()->name.Clone();
    }

    if (!inputs.rows.IsEmpty()) {
        InspectorCustomGroup group;
        group.tag = SceneInputsTag;
        group.name = Text(SceneInputsText);
        group.filterText = Text(SceneInputsText);
        group.afterFields = true;
        group.rows = inputs.rows.View();
        if (auto added = layout.AddCustomGroup(PostProcessCategory, Move(group)); !added) {
            return added;
        }
    }

    return output.rows.IsEmpty() ? Result<void>::Success()
                                 : layout.AddCustomRow(PostProcessCategory, Move(output.rows[0]));
}

Result<SharedPtr<ui::Element>> MaterialInstanceDetails::MakeMessage(Allocator& allocator,
                                                                    const Text& text,
                                                                    bool isWarning) const noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto label = ui::MakePlainLabel(allocator, args_.details.shaper, text, rowUi_.fontSize);
    if (!label) {
        return ElementResult::Failure(label.Error());
    }

    if (isWarning) {
        label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    }

    if (auto cut =
            ui::EnableEllipsis(*label.Value(), allocator, args_.details.shaper, rowUi_.fontSize);
        !cut) {
        return ElementResult::Failure(cut.Error());
    }

    return ElementResult::Success(SharedPtr<ui::Element>(label.Value()));
}

Result<SharedPtr<ui::ActionButton>>
MaterialInstanceDetails::MakeButton(Allocator& allocator, const Text& text, const Text& toolTip,
                                    bool isEnabled, Delegate<void()>&& onClicked) const noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator, allocator, args_.details.shaper);
    if (!button) {
        return button;
    }

    Result<void> made = button.Value()->Initialize(
        {.text = text.Clone(), .onClicked = Move(onClicked), .fontSize = rowUi_.fontSize});
    if (made) {
        made = ui::SetTextToolTip(*button.Value(), allocator, args_.details.shaper, toolTip);
    }

    if (!made) {
        return Result<SharedPtr<ui::ActionButton>>::Failure(made.Error());
    }

    button.Value()->SetEnabled(isEnabled);
    return button;
}

Result<SharedPtr<ui::Element>>
MaterialInstanceDetails::MakeUnknownRow(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto label =
        MakeMessage(allocator,
                    Text::Format(Text(UnknownOverridesText),
                                 {{"Count", static_cast<uint64>(shown_.unknownOverrides)}}),
                    true);
    auto button = MakeButton(allocator, Text(RemoveOverridesText), Text(RemoveOverridesToolTip),
                             !IsReadOnly(),
                             Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                                 if (const SharedPtr<MaterialInstanceDetails> self = weak.Lock()) {
                                     self->RemoveUnknownOverrides();
                                 }
                             }));
    auto stack =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!label || !button || !stack) {
        return ElementResult::Failure(!label    ? label.Error()
                                      : !button ? button.Error()
                                                : stack.Error());
    }

    const ui::StackPanel::SlotArgs slots[] = {
        {.size = ui::Fill(1), .align = ui::StackAlignment::Center, .content = label.Value()},
        {.padding = InstanceButtonPadding,
         .align = ui::StackAlignment::Center,
         .content = SharedPtr<ui::Element>(button.Value())},
    };
    if (auto built = stack.Value()->Construct({.slots = slots}); !built) {
        return ElementResult::Failure(built.Error());
    }

    return ElementResult::Success(SharedPtr<ui::Element>(stack.Value()));
}

Result<SharedPtr<ui::Element>> MaterialInstanceDetails::MakeSaveRow(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!row) {
        return ElementResult::Failure(row.Error());
    }

    if (auto added = AppendSaveButtons(allocator, *row.Value(), {}); !added) {
        return ElementResult::Failure(added.Error());
    }

    return ElementResult::Success(SharedPtr<ui::Element>(row.Value()));
}

Result<void>
MaterialInstanceDetails::AppendSaveButtons(Allocator& allocator, ui::StackPanel& row,
                                           const SharedPtr<ui::Element>& extra) noexcept {
    const auto run = [this](Delegate<void()> MaterialInstanceDetailsArgs::* action) noexcept {
        return Delegate<void()>::CreateLambda([weak = WeakFromThis(), action]() noexcept {
            if (const SharedPtr<MaterialInstanceDetails> self = weak.Lock()) {
                (self->args_.*action).ExecuteIfBound();
            }
        });
    };
    auto sibling = MakeButton(allocator, Text(SaveSiblingText), Text(SaveSiblingToolTip),
                              shown_.hasParent && args_.saveSibling.IsBound(),
                              run(&MaterialInstanceDetailsArgs::saveSibling));
    auto child =
        MakeButton(allocator, Text(SaveChildText), Text(SaveChildToolTip),
                   args_.saveChild.IsBound(), run(&MaterialInstanceDetailsArgs::saveChild));
    auto blank =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!sibling || !child || !blank) {
        return Result<void>::Failure(!sibling ? sibling.Error()
                                     : !child ? child.Error()
                                              : blank.Error());
    }

    // 단추는 오른쪽 끝에 놓는다.
    Result<void> added = row.TryAddSlot(blank.Value(), {.rule = ui::StackSizeRule::Fill});
    const SharedPtr<ui::Element> buttons[] = {extra, SharedPtr<ui::Element>(sibling.Value()),
                                              SharedPtr<ui::Element>(child.Value())};
    for (const SharedPtr<ui::Element>& button : buttons) {
        if (added && button) {
            added = row.TryAddSlot(button, {.before = InstanceButtonPadding,
                                            .after = InstanceButtonPadding,
                                            .alignment = ui::StackAlignment::Center});
        }
    }

    return added;
}

Result<void> MaterialInstanceDetails::CheckTextures(ShownState& out) noexcept {
    const Span<const MaterialInstanceRow> rows = args_.editing->Rows();
    // 끄는 동안에는 텍스처가 바뀌지 않는다.
    const bool isKept = args_.editing->IsDragging() && shown_.findings.Size() == rows.Size();
    const bool isChecked = ChecksMaterialInstanceTextures();
    Array<AssetId> used(allocator_);
    for (usize index = 0; index < rows.Size(); ++index) {
        MaterialTextureFinding finding;
        if (isKept) {
            finding = shown_.findings[index];
        } else if (isChecked && out.rows[index]) {
            auto checked =
                CheckMaterialInstanceTexture(*args_.packages, *args_.catalog, rows[index], used);
            if (!checked) {
                return Result<void>::Failure(checked.Error());
            }

            finding = checked.Value();
        }

        if (auto added = out.findings.TryPushBack(finding); !added) {
            return added;
        }
    }

    return isKept ? Result<void>::Success() : textures_.Track(*args_.packages, used.View());
}

Result<void> MaterialInstanceDetails::ReadShownState(ShownState& out) noexcept {
    const MaterialInstanceEditing& editing = *args_.editing;
    const MaterialInstanceFilter& filter = args_.filter;
    for (const MaterialInstanceRow& row : editing.Rows()) {
        const bool isActive = row.kind != MaterialInstanceRowKind::Parameter ||
                              row.parameter.isVisible || IsInHiddenLayer(row);
        const bool isShown = row.cell != MaterialInstanceCell::None &&
                             (isActive || filter.showInactive) &&
                             (row.own.isOverridden || !filter.onlyOverridden);
        if (auto added = out.rows.TryPushBack(isShown); !added) {
            return added;
        }
    }

    out.unknownOverrides = editing.UnknownOverrideCount();
    out.error = editing.ListError();
    out.hasParent = HasParent();
    out.isReadOnly = IsReadOnly();
    out.areLayersReadOnly = AreLayersReadOnly();
    return CheckTextures(out);
}

bool MaterialInstanceDetails::IsShown(usize row) const noexcept {
    return row < shown_.rows.Size() && shown_.rows[row];
}

bool MaterialInstanceDetails::AnyShown(Span<const usize> rows) const noexcept {
    for (const usize row : rows) {
        if (IsShown(row)) {
            return true;
        }
    }

    return false;
}

bool MaterialInstanceDetails::IsReadOnly() const noexcept {
    return args_.editing == nullptr || args_.editing->Document().IsReadOnly();
}

bool MaterialInstanceDetails::AreLayersReadOnly() const noexcept {
    return args_.editing == nullptr || args_.editing->AreLayersReadOnly();
}

bool MaterialInstanceDetails::HasParent() const noexcept {
    ObjectRegistry& objects = args_.editing->Document().History().Registry();
    auto lease =
        objects.Resolve<MaterialInstanceObject>(objects.OwnerAccess(), args_.editing->Settings());
    auto settings =
        lease ? lease.Value().Get() : Result<MaterialInstanceObject*>::Failure(lease.Error());
    if (!settings) {
        return false;
    }

    const MaterialInstanceObject& shown = *settings.Value();
    return !(isFunction_ ? shown.functionParent : shown.parent).assetId.IsNull();
}

bool MaterialInstanceDetails::AcceptsCurve(usize row, AssetId curve) const noexcept {
    if (args_.editing == nullptr) {
        return false;
    }

    const Span<const MaterialInstanceRow> rows = args_.editing->Rows();
    return row < rows.Size() && rows[row].curves.Contains(curve);
}

bool MaterialInstanceDetails::FlushRows(usize group) noexcept {
    if (args_.editing == nullptr) {
        return false;
    }

    // 줄이 바뀌면 묶음이 비워진다(SetOnRowsChanged). 앞의 번호로는 쓰지 않는다.
    args_.editing->Flush();
    return group < groups_.Size();
}

void MaterialInstanceDetails::SetGroupOverridden(usize group, bool isOverridden) noexcept {
    if (!FlushRows(group)) {
        return;
    }

    Array<usize> rows(allocator_);
    Result<void> written = CollectMaterialInstanceGroupRows(groups_.View(), group, rows);
    if (written) {
        written = args_.editing->SetOverridden(rows.View(), isOverridden,
                                               isOverridden ? EnableAllTitle : DisableAllTitle);
    }

    if (!written) {
        Log::Warning(LogEditorMaterial,
                     "The parameters of the group could not be turned {State} ({Error})",
                     isOverridden ? "on" : "off", ErrorCodeName(written.Error()));
    }
}

void MaterialInstanceDetails::RemoveUnknownOverrides() noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    if (auto removed = args_.editing->RemoveUnknownOverrides(); !removed) {
        Log::Warning(LogEditorMaterial, "The unused overrides could not be removed ({Error})",
                     ErrorCodeName(removed.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
