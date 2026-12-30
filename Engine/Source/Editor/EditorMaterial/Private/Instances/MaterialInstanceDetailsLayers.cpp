#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceDetails.h"

#include "../EditorMaterialLog.h"
#include "../Layers/MaterialLayerHeader.h"
#include "../Layers/MaterialLayerPicks.h"
#include "../MaterialIconButton.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceRow.h"
#include "MaterialInstanceRowLabel.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <Object/NativeClass.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>

// 레이어 탭의 내용이다(Docs/Design/MaterialEditor 15.8절 — UE
// SMaterialLayersFunctionsInstanceTree).
namespace rocks::editor {

namespace {

constexpr StringView LayersCategory = "Material Layers";
// 속성 객체(MaterialInstanceObject)의 분류다. 세부 탭에 있으므로 여기서는 숨긴다.
constexpr StringView SettingCategories[] = {"General", "Previewing", "Post Process Overrides",
                                            "Function"};

constexpr StringView LayersBarTag = "Bar";
constexpr StringView LayersMessageTag = "Message";
constexpr StringView LayerAssetTag = "Layer";
constexpr StringView BlendAssetTag = "Blend";

constexpr usize LayerTagBytes = 64;
constexpr float LayerRowGap = 2.0f;
constexpr Vec2 LayerFilterIconSize{14.0f, 14.0f};

// 화면의 글이다(UE).
constexpr TextLiteral LayersCategoryText = Loc("MaterialEditor.Layers.Title", "Material Layers");
constexpr TextLiteral NoStackText =
    Loc("MaterialEditor.Layers.NoStack",
        "Add a Material Attribute Layers parameter to the parent to see its layers here.");
constexpr TextLiteral NoLayerNodeText = Loc(
    "MaterialEditor.Layers.NoNode", "Add a Material Attribute Layers parameter to see it here.");
constexpr TextLiteral BrokenStackText =
    Loc("MaterialEditor.Layers.Unreadable", "The layers could not be read ({Error}).");
constexpr TextLiteral AddLayerToolTip =
    Loc("MaterialEditor.Layers.AddToolTip", "Add a new layer and a blend");
constexpr TextLiteral RelinkText = Loc("MaterialEditor.Layers.Relink", "Relink");
constexpr TextLiteral RelinkToolTip =
    Loc("MaterialEditor.Layers.RelinkToolTip", "Relink to Parent Layers and Blends");
constexpr TextLiteral UnnamedLayerText = Loc("MaterialEditor.Layers.Unnamed", "Layer");
constexpr TextLiteral LayerAssetText = Loc("MaterialEditor.Layers.LayerAsset", "Layer Asset");
constexpr TextLiteral BlendAssetText = Loc("MaterialEditor.Layers.BlendAsset", "Blend Asset");
constexpr TextLiteral FilterLayersToolTip =
    Loc("MaterialEditor.Layers.FilterToolTip",
        "Filter asset picker to only show related layers or blends. \nStaying within the "
        "inheritance hierarchy can improve instruction count.");
constexpr TextLiteral SaveLayerChildText = Loc("MaterialEditor.Layers.SaveChild", "Save Child");
constexpr TextLiteral SaveLayerChildToolTip =
    Loc("MaterialEditor.Layers.SaveChildToolTip", "Save To Child Instance");

// undo 이름이다(UE).
constexpr StringView AddLayerTitle = "Add a new Layer and a Blend into it";
constexpr StringView RemoveLayerTitle = "Remove a Layer and the attached Blend";
constexpr StringView MoveLayerTitle = "Move Layer";
constexpr StringView RenameLayerTitle = "Renamed layer and blend section";
constexpr StringView ToggleLayerTitle = "Toggles visibility for a blended layer";
constexpr StringView UnlinkLayerTitle = "Unlink a layer from the parent";
constexpr StringView RelinkLayersTitle = "Relink layers to parent";
constexpr StringView SetFunctionTitle = "Set Layer or Blend Asset";
constexpr StringView FilterLayersTitle = "Filter Layer or Blend Assets";

using StackChange = Delegate<Result<bool>(MaterialLayerStackView&)>;

} // namespace

Result<void>
MaterialInstanceDetails::BuildLayers(InspectorLayoutBuilder& layout,
                                     Span<const MaterialInstanceRowLabel> labels) noexcept {
    groups_.Clear();
    Result<void> built = Result<void>::Success();
    for (const StringView category : SettingCategories) {
        if (built) {
            built = layout.HideCategory(category);
        }
    }

    if (built) {
        built = layout.EditCategory(LayersCategory, InspectorCategoryPriority::Default,
                                    Text(LayersCategoryText));
    }

    if (!built) {
        return built;
    }

    const MaterialInstanceLayers& layers = args_.editing->Layers();
    if (shown_.error != ErrorCode::None && !layers.hasStack && layers.error == ErrorCode::None) {
        return AddLayersMessage(layout, ParentProblemText(), true);
    }

    if (!layers.hasStack && layers.error == ErrorCode::None) {
        return AddLayersMessage(
            layout, Text(args_.editing->EditsOnlyLayers() ? NoLayerNodeText : NoStackText), false);
    }

    built = AddLayersBar(layout);
    if (built && layers.error != ErrorCode::None) {
        return AddLayersMessage(
            layout,
            Text::Format(Text(BrokenStackText),
                         {{"Error", Text::FromValue(ErrorCodeName(layers.error))}}),
            true);
    }

    // 도구 줄 하나를 뺀다.
    GroupRoom room{.rows = InspectorMaxCustomRows - 1, .groups = InspectorMaxCustomGroups};
    for (usize index = layers.own.layers.Size(); built && index > 0 && !room.isFull; --index) {
        built = AddLayer(layout, labels, index - 1, room);
    }

    return built;
}

Result<void> MaterialInstanceDetails::AddLayersMessage(InspectorLayoutBuilder& layout,
                                                       const Text& text, bool isWarning) noexcept {
    InspectorCustomRow row;
    row.tag = LayersMessageTag;
    row.name = text.Clone();
    row.filterText = text.Clone();
    row.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), shown = text.Clone(), isWarning](Allocator& allocator) noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self ? self->MakeMessage(allocator, shown, isWarning)
                        : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(LayersCategory, Move(row));
}

Result<void> MaterialInstanceDetails::AddLayersBar(InspectorLayoutBuilder& layout) noexcept {
    InspectorCustomRow row;
    row.tag = LayersBarTag;
    row.name = Text(LayersCategoryText);
    row.filterText = Text(LayersCategoryText);
    row.makeWholeRow =
        InspectorRowFactory::CreateLambda([weak = WeakFromThis()](Allocator& allocator) noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self ? self->MakeLayersBar(allocator)
                        : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(LayersCategory, Move(row));
}

Result<SharedPtr<ui::Element>>
MaterialInstanceDetails::MakeLayersBar(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (args_.editing == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    const MaterialInstanceLayers& layers = args_.editing->Layers();
    const SharedPtr<ui::TextShaper>& shaper = args_.details.shaper;
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto add =
        MakeMaterialIconButton(allocator, shaper, ui::icons::PlusCircle, Text(AddLayerToolTip),
                               Delegate<void()>::CreateLambda([weak]() noexcept {
                                   if (const auto self = weak.Lock()) {
                                       self->AddLayerOnTop();
                                   }
                               }));
    if (!row || !add) {
        return ElementResult::Failure(!row ? row.Error() : add.Error());
    }

    add.Value()->SetEnabled(!AreLayersReadOnly() && layers.error == ErrorCode::None);
    const ui::StackSlot slot{.after = LayerRowGap, .alignment = ui::StackAlignment::Center};
    if (auto added = row.Value()->TryAddSlot(add.Value(), slot); !added) {
        return ElementResult::Failure(added.Error());
    }

    if (args_.editing->EditsOnlyLayers()) {
        // 되돌릴 부모도 저장할 인스턴스도 없다.
        return ElementResult::Success(SharedPtr<ui::Element>(row.Value()));
    }

    auto reset = SharedPtr<ui::ResetToDefaultButton>::TryMake(allocator, allocator, shaper);
    if (!reset) {
        return ElementResult::Failure(reset.Error());
    }

    if (auto made = reset.Value()->Initialize(); !made) {
        return ElementResult::Failure(made.Error());
    }

    reset.Value()->SetDiffers(layers.isOverridden && !IsReadOnly());
    reset.Value()->SetOnReset(Delegate<void()>::CreateLambda([weak]() noexcept {
        if (const auto self = weak.Lock()) {
            self->ResetLayers();
        }
    }));

    SharedPtr<ui::Element> relink;
    if (layers.error == ErrorCode::None && HasUnlinkedMaterialLayers(layers.own)) {
        auto button = MakeButton(allocator, Text(RelinkText), Text(RelinkToolTip), !IsReadOnly(),
                                 Delegate<void()>::CreateLambda([weak]() noexcept {
                                     if (const auto self = weak.Lock()) {
                                         self->RelinkLayers();
                                     }
                                 }));
        if (!button) {
            return ElementResult::Failure(button.Error());
        }

        relink = SharedPtr<ui::Element>(button.Value());
    }

    Result<void> made = row.Value()->TryAddSlot(reset.Value(), slot);
    if (made) {
        made = AppendSaveButtons(allocator, *row.Value(), relink);
    }

    return made ? ElementResult::Success(SharedPtr<ui::Element>(row.Value()))
                : ElementResult::Failure(made.Error());
}

Result<void> MaterialInstanceDetails::AddLayer(InspectorLayoutBuilder& layout,
                                               Span<const MaterialInstanceRowLabel> labels,
                                               usize index, GroupRoom& room) noexcept {
    const MaterialLayerView& layer = args_.editing->Layers().own.layers[index];
    const Guid layerId = layer.value.layerId;
    const bool isBackground = index == 0;
    const bool isEmpty =
        layer.value.layer == Guid{} || (!isBackground && layer.value.blend == Guid{});
    if (isEmpty && !openedLayers_.Contains(layerId)) {
        if (auto kept = openedLayers_.TryPushBack(layerId); !kept) {
            return kept;
        }
    }

    const usize assetRows = isBackground ? 1 : 2;
    if (room.groups == 0 || room.rows < assetRows) {
        room.isFull = true;
        Log::Warning(LogEditorMaterial, "The material instance has more layers than can be shown");
        return Result<void>::Success();
    }

    StringBuilder<LayerTagBytes> tag(allocator_);
    if (auto named = tag.TryAppendFormat("{}", layerId); !named) {
        return named;
    }

    InspectorCustomRow assets[2] = {MakeLayerAssetRow(layerId, MaterialLayerSlot::Layer),
                                    MakeLayerAssetRow(layerId, MaterialLayerSlot::Blend)};
    InspectorCustomGroup group;
    group.tag = tag.View();
    group.name = layer.displayName.IsEmpty() ? Text(UnnamedLayerText)
                                             : Text::FromValue(layer.displayName.View());
    group.filterText = group.name.Clone();
    group.initiallyCollapsed = !openedLayers_.Contains(layerId);
    group.makeWholeRow = InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), layerId](Allocator& allocator) noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self ? self->MakeLayerHeader(allocator, layerId)
                        : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    group.rows = Span<InspectorCustomRow>(assets, assetRows);
    if (auto added = layout.AddCustomGroup(LayersCategory, Move(group)); !added) {
        return added;
    }

    --room.groups;
    room.rows -= assetRows;
    const MaterialLayerScope scopes[] = {{material::ParameterScopeKind::Layer, layerId},
                                         {material::ParameterScopeKind::LayerBlend, layerId}};
    for (const MaterialLayerScope& scope : scopes) {
        const usize first = groups_.Size();
        auto made = AddMaterialLayerGroups(args_.editing->Rows(), scope, groups_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added =
                AddGroups(layout, labels,
                          {.category = LayersCategory, .outer = tag.View(), .first = first}, room);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

InspectorCustomRow MaterialInstanceDetails::MakeLayerAssetRow(Guid layerId,
                                                              MaterialLayerSlot slot) noexcept {
    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    const bool isLayer = slot == MaterialLayerSlot::Layer;
    InspectorCustomRow row;
    row.tag = isLayer ? LayerAssetTag : BlendAssetTag;
    row.name = Text(isLayer ? LayerAssetText : BlendAssetText);
    row.filterText = row.name.Clone();
    row.makeValue =
        InspectorRowFactory::CreateLambda([weak, layerId, slot](Allocator& allocator) noexcept {
            const SharedPtr<MaterialInstanceDetails> self = weak.Lock();
            return self ? self->MakeLayerAsset(allocator, layerId, slot)
                        : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    if (args_.editing->EditsOnlyLayers()) {
        return row;
    }

    row.reset = Delegate<void()>::CreateLambda([weak, layerId, slot]() noexcept {
        if (const auto self = weak.Lock()) {
            self->SetLayerFunction(layerId, slot, self->ParentLayerFunction(layerId, slot));
        }
    });
    row.resetVisible = Delegate<bool()>::CreateLambda([weak, layerId, slot]() noexcept {
        const auto self = weak.Lock();
        return self && !self->IsReadOnly() &&
               self->LayerFunction(layerId, slot) != self->ParentLayerFunction(layerId, slot);
    });
    return row;
}

Result<SharedPtr<ui::Element>> MaterialInstanceDetails::MakeLayerHeader(Allocator& allocator,
                                                                        Guid layerId) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (args_.editing == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const MaterialLayerStackView& stack = args_.editing->Layers().own;
    const usize index = FindMaterialLayer(stack, layerId);
    if (index == IndexNone) {
        // 다시 짓기 전의 줄이다.
        return ElementResult::Failure(ErrorCode::NotFound);
    }

    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    const MaterialLayerView& layer = stack.layers[index];
    MaterialLayerHeaderArgs args;
    args.stack = args_.editing;
    args.layerId = layerId;
    args.name = layer.displayName.View();
    args.isBackground = index == 0;
    args.isVisible = layer.value.visible;
    args.isLinked = layer.linkState == MaterialLayerLinkState::LinkedToParent;
    args.isReadOnly = AreLayersReadOnly();
    args.layer = AssetId{layer.value.layer};
    args.blend = AssetId{layer.value.blend};
    args.toggleVisible = Delegate<void(bool)>::CreateLambda([weak,
                                                             layerId](bool isIsolating) noexcept {
        if (const auto self = weak.Lock()) {
            self->EditLayer(layerId, ToggleLayerTitle,
                            LayerChange::CreateLambda([isIsolating](MaterialLayerStackView& at,
                                                                    usize found) noexcept {
                                return Result<bool>::Success(
                                    isIsolating ? IsolateMaterialLayer(at, found)
                                                : SetMaterialLayerVisible(
                                                      at, found, !at.layers[found].value.visible));
                            }));
        }
    });
    args.rename =
        Delegate<bool(StringView)>::CreateLambda([weak, layerId](StringView name) noexcept {
            const auto self = weak.Lock();
            return self &&
                   self->EditLayer(layerId, RenameLayerTitle,
                                   LayerChange::CreateLambda(
                                       [name](MaterialLayerStackView& at, usize found) noexcept {
                                           return RenameMaterialLayer(at, found, name);
                                       }));
        });
    args.unlink = Delegate<void()>::CreateLambda([weak, layerId]() noexcept {
        if (const auto self = weak.Lock()) {
            self->EditLayer(
                layerId, UnlinkLayerTitle,
                LayerChange::CreateLambda([](MaterialLayerStackView& at, usize found) noexcept {
                    return Result<bool>::Success(UnlinkMaterialLayer(at, found));
                }));
        }
    });
    args.remove = Delegate<void()>::CreateLambda([weak, layerId]() noexcept {
        if (const auto self = weak.Lock()) {
            self->EditLayer(
                layerId, RemoveLayerTitle,
                LayerChange::CreateLambda([](MaterialLayerStackView& at, usize found) noexcept {
                    return RemoveMaterialLayer(at, found);
                }));
        }
    });
    args.drop = Delegate<void(Guid, bool)>::CreateLambda(
        [weak, layerId](Guid moved, bool isAbove) noexcept {
            if (const auto self = weak.Lock()) {
                self->DropLayer(moved, layerId, isAbove);
            }
        });
    auto header = MaterialLayerHeader::Make(allocator, rowUi_, Move(args));
    return header ? ElementResult::Success(SharedPtr<ui::Element>(header.Value()))
                  : ElementResult::Failure(header.Error());
}

Result<SharedPtr<ui::Element>>
MaterialInstanceDetails::MakeLayerAsset(Allocator& allocator, Guid layerId,
                                        MaterialLayerSlot slot) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    auto entry = InspectorAssetEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = GeneratedType<MaterialFunctionBase>::Id(),
         .current = Delegate<AssetId()>::CreateLambda([weak, layerId, slot]() noexcept {
             const auto self = weak.Lock();
             return self ? self->LayerFunction(layerId, slot) : AssetId{};
         }),
         .onChanged =
             Delegate<void(AssetId)>::CreateLambda([weak, layerId, slot](AssetId picked) noexcept {
                 if (const auto self = weak.Lock()) {
                     self->SetLayerFunction(layerId, slot, picked);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const auto self = weak.Lock();
             return self && !self->AreLayersReadOnly();
         }),
         .accepts =
             Delegate<bool(AssetId)>::CreateLambda([weak, layerId, slot](AssetId asset) noexcept {
                 const auto self = weak.Lock();
                 return self && self->AcceptsLayerFunction(layerId, slot, asset);
             })});
    auto filter = MakeLayerFilter(allocator, layerId, slot);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!entry || !filter || !line) {
        return ElementResult::Failure(!entry    ? entry.Error()
                                      : !filter ? filter.Error()
                                                : line.Error());
    }

    Result<void> made = line.Value()->TryAddSlot(
        entry.Value(), {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    if (made) {
        made = line.Value()->TryAddSlot(
            filter.Value(), {.before = LayerRowGap, .alignment = ui::StackAlignment::Center});
    }

    if (!made || args_.editing == nullptr || args_.editing->EditsOnlyLayers()) {
        // 머티리얼에는 자식으로 저장할 값이 없다.
        return made ? ElementResult::Success(SharedPtr<ui::Element>(line.Value()))
                    : ElementResult::Failure(made.Error());
    }

    auto save = MakeButton(allocator, Text(SaveLayerChildText), Text(SaveLayerChildToolTip),
                           args_.saveLayerChild.IsBound() && !IsReadOnly() &&
                               !LayerFunction(layerId, slot).IsNull(),
                           Delegate<void()>::CreateLambda([weak, layerId, slot]() noexcept {
                               if (const auto self = weak.Lock()) {
                                   self->args_.saveLayerChild.ExecuteIfBound(layerId, slot);
                               }
                           }));
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Vertical);
    if (!save || !column) {
        return ElementResult::Failure(!save ? save.Error() : column.Error());
    }

    made = column.Value()->TryAddSlot(line.Value(), {});
    if (made) {
        // 단추는 오른쪽 끝에 놓는다.
        made = column.Value()->TryAddSlot(
            save.Value(),
            {.before = LayerRowGap, .after = LayerRowGap, .alignment = ui::StackAlignment::End});
    }

    return made ? ElementResult::Success(SharedPtr<ui::Element>(column.Value()))
                : ElementResult::Failure(made.Error());
}

Result<SharedPtr<ui::Element>>
MaterialInstanceDetails::MakeLayerFilter(Allocator& allocator, Guid layerId,
                                         MaterialLayerSlot slot) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const WeakPtr<MaterialInstanceDetails> weak = WeakFromThis();
    auto toggle = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!toggle || !image) {
        return ElementResult::Failure(!toggle ? toggle.Error() : image.Error());
    }

    ui::CheckBox& box = *toggle.Value();
    image.Value()->SetDesiredSize(LayerFilterIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> made = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Filter, LayerFilterIconSize, ui::ThemeSlot::Foreground));
    if (made) {
        made = box.SetThemeCheckBoxStyle(ui::ToggleButtonCheckBoxAltStyleName,
                                         ui::DefaultToggleButtonCheckBoxAltStyle);
    }

    if (made) {
        made = box.TryAddChild(image.Value());
    }

    if (made) {
        made = ui::SetTextToolTip(box, allocator, args_.details.shaper, Text(FilterLayersToolTip));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    box.SetEnabled(!AreLayersReadOnly());
    box.BindState(Delegate<ui::CheckState()>::CreateLambda([weak, layerId, slot]() noexcept {
        const auto self = weak.Lock();
        return self && self->IsLayerRestricted(layerId, slot) ? ui::CheckState::Checked
                                                              : ui::CheckState::Unchecked;
    }));
    box.SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda([weak, layerId,
                                                                   slot](ui::CheckState) noexcept {
        const auto self = weak.Lock();
        if (!self) {
            return;
        }

        const bool isRestricted = !self->IsLayerRestricted(layerId, slot);
        self->EditLayer(layerId, FilterLayersTitle,
                        LayerChange::CreateLambda(
                            [slot, isRestricted](MaterialLayerStackView& at, usize found) noexcept {
                                return Result<bool>::Success(
                                    SetMaterialLayerRestricted(at, found, slot, isRestricted));
                            }));
    }));
    return ElementResult::Success(SharedPtr<ui::Element>(toggle.Value()));
}

bool MaterialInstanceDetails::IsInHiddenLayer(const MaterialInstanceRow& row) const noexcept {
    const material::ParameterScope& scope = row.parameter.key.scope;
    if (scope.kind != material::ParameterScopeKind::Layer &&
        scope.kind != material::ParameterScopeKind::LayerBlend) {
        return false;
    }

    const MaterialLayerStackView& stack = args_.editing->Layers().own;
    const usize index = FindMaterialLayer(stack, scope.layer);
    return index != IndexNone && !stack.layers[index].value.visible;
}

AssetId MaterialInstanceDetails::LayerFunction(Guid layerId,
                                               MaterialLayerSlot slot) const noexcept {
    if (args_.editing == nullptr) {
        return {};
    }

    const MaterialLayerStackView& stack = args_.editing->Layers().own;
    return AssetId{MaterialLayerFunctionAt(stack, FindMaterialLayer(stack, layerId), slot)};
}

AssetId MaterialInstanceDetails::ParentLayerFunction(Guid layerId,
                                                     MaterialLayerSlot slot) const noexcept {
    if (args_.editing == nullptr) {
        return {};
    }

    const MaterialLayerStackView& stack = args_.editing->Layers().parent;
    return AssetId{MaterialLayerFunctionAt(stack, FindMaterialLayer(stack, layerId), slot)};
}

bool MaterialInstanceDetails::IsLayerRestricted(Guid layerId,
                                                MaterialLayerSlot slot) const noexcept {
    if (args_.editing == nullptr) {
        return false;
    }

    const MaterialLayerStackView& stack = args_.editing->Layers().own;
    const usize index = FindMaterialLayer(stack, layerId);
    if (index == IndexNone) {
        return false;
    }

    const MaterialLayerView& layer = stack.layers[index];
    return slot == MaterialLayerSlot::Layer ? layer.restrictsLayer : layer.restrictsBlend;
}

bool MaterialInstanceDetails::AcceptsLayerFunction(Guid layerId, MaterialLayerSlot slot,
                                                   AssetId asset) const noexcept {
    if (args_.editing == nullptr || args_.details.assets == nullptr) {
        return false;
    }

    const MaterialLayerChoices& choices = args_.editing->Layers().choices;
    const Array<Guid>& listed = slot == MaterialLayerSlot::Layer ? choices.layers : choices.blends;
    if (choices.isLimited && !listed.Contains(asset.value)) {
        return false;
    }

    const AssetIndex& index = args_.details.assets->Service().Index();
    AssetId related{};
    if (IsLayerRestricted(layerId, slot)) {
        // 지금 함수의 뿌리를 모르면 좁히지 않는다.
        const auto root =
            FindMaterialFunctionRoot(*args_.packages, index, LayerFunction(layerId, slot));
        related = root ? root.Value().function : AssetId{};
    }

    return CanPickMaterialLayerFunction(*args_.packages, index, slot, related, asset);
}

void MaterialInstanceDetails::SetLayerFunction(Guid layerId, MaterialLayerSlot slot,
                                               AssetId function) noexcept {
    EditLayer(layerId, SetFunctionTitle,
              LayerChange::CreateLambda(
                  [slot, function](MaterialLayerStackView& stack, usize index) noexcept {
                      return Result<bool>::Success(
                          SetMaterialLayerFunction(stack, index, slot, function.value));
                  }));
}

void MaterialInstanceDetails::AddLayerOnTop() noexcept {
    const Result<Guid> layerId = TryNewGuid();
    if (!layerId) {
        Log::Warning(LogEditorMaterial, "A layer could not be added ({Error})",
                     ErrorCodeName(layerId.Error()));
        return;
    }

    EditLayers(
        AddLayerTitle,
        StackChange::CreateLambda([id = layerId.Value()](MaterialLayerStackView& stack) noexcept {
            const auto added = AddMaterialLayer(stack, id);
            return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
        }));
}

void MaterialInstanceDetails::RelinkLayers() noexcept {
    EditLayers(RelinkLayersTitle,
               StackChange::CreateLambda([this](MaterialLayerStackView& stack) noexcept {
                   return RelinkMaterialLayers(stack, args_.editing->Layers().parent);
               }));
}

void MaterialInstanceDetails::ResetLayers() noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    if (auto reset = args_.editing->ResetLayers(); !reset) {
        Log::Warning(LogEditorMaterial, "The layers could not be reset ({Error})",
                     ErrorCodeName(reset.Error()));
    }
}

void MaterialInstanceDetails::DropLayer(Guid moved, Guid target, bool isAbove) noexcept {
    EditLayer(moved, MoveLayerTitle,
              LayerChange::CreateLambda([target, isAbove](MaterialLayerStackView& stack,
                                                          usize from) noexcept {
                  // 끄는 사이 다른 편집이 지웠을 수 있다.
                  const usize at = FindMaterialLayer(stack, target);
                  return at == IndexNone ? Result<bool>::Success(false)
                                         : MoveMaterialLayer(stack, from, isAbove ? at + 1 : at);
              }));
}

bool MaterialInstanceDetails::EditLayer(Guid layerId, StringView title,
                                        const LayerChange& change) noexcept {
    return EditLayers(
        title,
        StackChange::CreateLambda([layerId, &change](MaterialLayerStackView& stack) noexcept {
            const usize index = FindMaterialLayer(stack, layerId);
            return index == IndexNone ? Result<bool>::Success(false) : change.Execute(stack, index);
        }));
}

bool MaterialInstanceDetails::EditLayers(StringView title, const StackChange& change) noexcept {
    if (args_.editing == nullptr) {
        return false;
    }

    // 미룬 편집을 먼저 쓴다. 고친 스택은 그 뒤의 것이어야 한다.
    args_.editing->Flush();
    const auto edited = args_.editing->EditLayers(title, change);
    if (!edited) {
        Log::Warning(LogEditorMaterial, "The layers could not be changed: '{Title}' ({Error})",
                     title, ErrorCodeName(edited.Error()));
    }

    return edited && edited.Value();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
