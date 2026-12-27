#include "../Private/Instances/MaterialInstanceDetails.h"
#include "../Private/Instances/MaterialInstanceGroups.h"
#include "../Private/Layers/MaterialLayerHeader.h"
#include "MaterialInstanceDetailsTestPanel.h"
#include "MaterialLayerTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>

// 인스턴스 창의 Layer Parameters 탭 시험이다(Docs/Design/MaterialEditor 15.8절): 레이어의 순서와
// 줄, 보이지 않게 한 레이어, 도구 줄의 단추들, 스택이 없거나 깨졌을 때.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialInstanceDetailsView;
using editor::MaterialInstanceGroup;
using editor::MaterialLayerHeader;
using editor::MaterialLayerSlot;
using material::ParameterScopeKind;

constexpr StringView LayersRoot = "Material Layers";
constexpr StringView Moss = "Moss";
constexpr StringView Background = "Background";
constexpr StringView LayerAsset = "Layer Asset";
constexpr StringView BlendAsset = "Blend Asset";
constexpr StringView LayerValues = "Layer Parameters";
constexpr StringView BlendValues = "Blend Parameters";
constexpr StringView Scalars = "Scalar Parameter Values";
constexpr usize MossLayer = 1;

// 레이어의 묶음 하나다.
MaterialLayerScope LayerScope(Guid layer) noexcept {
    return {ParameterScopeKind::Layer, layer};
}

struct LayersPanel {
    explicit LayersPanel(MaterialInstanceBench& bench) noexcept
        : panel(bench, MaterialInstanceDetailsView::Layers) {
        if (panel.ready) {
            panel.details->SetFilter({.showInactive = true});
        }
    }

    // 도구 줄이나 머리 줄의 단추를 누른다.
    static bool Press(ui::Element* button) noexcept {
        return button != nullptr &&
               button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
    }

    // Relink가 보이면 Save 단추 둘 앞에 있다.
    bool HasRelink() noexcept {
        return panel.FindInRow<ui::ActionButton>({LayersRoot, LayersRoot}, 2) != nullptr;
    }

    MaterialLayerHeader* Header(StringView layer) noexcept {
        return panel.FindInRow<MaterialLayerHeader>({LayersRoot, layer});
    }

    DetailsPanel panel;
};

} // namespace

// 세부 탭의 묶음에는 레이어의 파라미터가 없다. 자리 하나의 줄만 그 자리의 묶음에 든다.
TEST(MaterialInstanceGroups_LayersAreApart) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    const Span<const MaterialInstanceRow> rows = bench.instances->Rows();
    Array<MaterialInstanceGroup> groups(bench.env.allocator);
    REQUIRE(editor::BuildMaterialInstanceGroups(rows, groups));
    for (const MaterialInstanceGroup& group : groups) {
        CHECK(!group.slot.HasValue());
        for (const usize row : group.rows) {
            CHECK(rows[row].parameter.key.scope.kind == ParameterScopeKind::Global);
        }
    }

    groups.Clear();
    const auto moss = editor::AddMaterialLayerGroups(rows, LayerScope(MossLayerId), groups);
    REQUIRE(moss && moss.Value() == 0 && groups.Size() == 2);
    CHECK(groups[0].slot == Optional<ParameterScopeKind>(ParameterScopeKind::Layer));
    CHECK(groups[0].rows.IsEmpty() && groups[1].parent == 0);
    REQUIRE(groups[1].rows.Size() == 1);
    CHECK(groups[1].rows[0] == bench.LayerRowOf(ParameterScopeKind::Layer, MossLayerId, "gloss"));

    // 뒤에 붙인다. 두 자리의 이름표는 겹치지 않는다.
    const auto mix =
        editor::AddMaterialLayerGroups(rows, {ParameterScopeKind::LayerBlend, MossLayerId}, groups);
    REQUIRE(mix && mix.Value() == 2 && groups.Size() == 4);
    CHECK(groups[3].parent == 2);
    CHECK(groups[0].tag.View() != groups[2].tag.View());
    CHECK(groups[1].tag.View() != groups[3].tag.View());

    // 줄이 없는 자리다.
    const auto none = editor::AddMaterialLayerGroups(rows, LayerScope(NewLayerId), groups);
    CHECK(none && none.Value() == IndexNone && groups.Size() == 4);
}

// 맨 위 레이어부터다. 레이어마다 에셋 줄과 파라미터의 묶음이 있고 배경에는 혼합이 없다. 속성의
// 분류는 없다.
TEST(MaterialInstanceDetailsLayers_TopLayerFirst) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    CHECK(panel.Lists(0, {LayersRoot}));
    CHECK(panel.Lists(panel.Find({LayersRoot}), {LayersRoot, Moss, Background}));
    CHECK(panel.Lists(panel.Find({LayersRoot, Moss}),
                      {LayerAsset, BlendAsset, LayerValues, BlendValues}));
    CHECK(panel.Lists(panel.Find({LayersRoot, Moss, LayerValues, Scalars}), {"gloss"}));
    CHECK(panel.Lists(panel.Find({LayersRoot, Moss, BlendValues, Scalars}), {"Mix"}));
    CHECK(panel.Lists(panel.Find({LayersRoot, Background}), {LayerAsset, LayerValues}));

    // 세부 탭에는 레이어의 파라미터가 없다.
    DetailsPanel details(bench);
    REQUIRE(details.ready);
    details.details->SetFilter({.showInactive = true});
    CHECK(details.Lists(details.Find({"Parameter Groups", Scalars}), {"Gloss", "Shade"}));
}

// 묶음의 머리 줄이다. 배경에는 눈과 지우기가 없다. 보이지 않게 한 레이어의 줄은 꺼진 채 남는다.
TEST(MaterialInstanceDetailsLayers_HeaderEditsTheLayer) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    MaterialLayerHeader* header = layers.Header(Background);
    REQUIRE(header != nullptr);
    CHECK(!header->EyeButton() && !header->RemoveButton() && !header->NameBox());

    header = layers.Header(Moss);
    REQUIRE(header != nullptr && header->EyeButton() && header->NameBox());
    REQUIRE(LayersPanel::Press(header->EyeButton().Get()));
    CHECK(!bench.Stack().layers[MossLayer].value.visible);
    CHECK(bench.UndoCount() == 1);
    ui::PropertyGridItem item;
    REQUIRE(panel.Source().Describe(panel.Find({LayersRoot, Moss, LayerValues, Scalars, "gloss"}),
                                    item));
    CHECK(!item.enabled);

    // 이어진 레이어만 끊는다. 끊으면 단추가 없어지고 도구 줄에 Relink가 생긴다.
    CHECK(!layers.HasRelink());
    REQUIRE(LayersPanel::Press(panel.FindInRow<ui::ActionButton>({LayersRoot, Moss})));
    CHECK(bench.Stack().layers[MossLayer].linkState == MaterialLayerLinkState::UnlinkedFromParent);
    CHECK(panel.FindInRow<ui::ActionButton>({LayersRoot, Moss}) == nullptr);
    REQUIRE(layers.HasRelink());

    header = layers.Header(Moss);
    REQUIRE(header != nullptr && LayersPanel::Press(header->RemoveButton().Get()));
    CHECK(bench.Stack().layers.Size() == 1 && bench.OverridesStack());
    CHECK(panel.Lists(panel.Find({LayersRoot}), {LayersRoot, Background}));
}

// 더한 레이어는 맨 위에 펼친 채 생긴다. Relink는 지운 레이어까지 돌려놓고, 되돌리기 화살표는
// 스택과 값을 모두 부모로 되돌린다.
TEST(MaterialInstanceDetailsLayers_BarAddsRelinksAndResets) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    REQUIRE(LayersPanel::Press(panel.FindInRow<ui::Button>({LayersRoot, LayersRoot})));
    REQUIRE(bench.Stack().layers.Size() == 3);
    CHECK(panel.Lists(panel.Find({LayersRoot}), {LayersRoot, "Layer 2", Moss, Background}));
    ui::PropertyGridItem item;
    REQUIRE(panel.Source().Describe(panel.Find({LayersRoot, "Layer 2"}), item));
    CHECK(panel.Source().InitialExpansion(item, false, false));
    REQUIRE(panel.Source().Describe(panel.Find({LayersRoot, Moss}), item));
    CHECK(!panel.Source().InitialExpansion(item, false, true));

    MaterialLayerHeader* header = layers.Header(Moss);
    REQUIRE(header != nullptr && LayersPanel::Press(header->RemoveButton().Get()));
    REQUIRE(layers.HasRelink());
    REQUIRE(LayersPanel::Press(panel.FindInRow<ui::ActionButton>({LayersRoot, LayersRoot})));
    CHECK(FindMaterialLayer(bench.Stack(), MossLayerId) != IndexNone);
    CHECK(bench.Stack().layers.Size() == 3 && !layers.HasRelink());

    auto* reset = panel.FindInRow<ui::ResetToDefaultButton>({LayersRoot, LayersRoot});
    REQUIRE(LayersPanel::Press(reset));
    CHECK(!bench.OverridesStack() && bench.Stack().layers.Size() == 2);
}

// 에셋 줄의 되돌리기는 부모의 함수를 넣는다. 거르기와 Save Child는 그 자리만 다룬다.
TEST(MaterialInstanceDetailsLayers_AssetRow) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    const auto isDifferent = [&panel]() noexcept {
        ui::PropertyGridItem item;
        CHECK(panel.Source().Describe(panel.Find({LayersRoot, Moss, LayerAsset}), item));
        return item.customResetVisible;
    };
    CHECK(!isDifferent());
    const auto change =
        LayerInstanceBench::LayerChange::CreateLambda([](MaterialLayerStackView& stack) noexcept {
            return Result<bool>::Success(editor::SetMaterialLayerFunction(
                stack, MossLayer, MaterialLayerSlot::Layer, FixedId(BaseFunctionId).value));
        });
    REQUIRE(bench.instances->EditLayers("Set", change));
    CHECK(panel.Lists(panel.Find({LayersRoot, Moss, LayerValues, Scalars}), {"Gloss"}));
    CHECK(isDifferent());
    panel.Source().OnResetToDefault(panel.Find({LayersRoot, Moss, LayerAsset}));
    CHECK(bench.Stack().layers[MossLayer].value.layer == FixedId(NextFunctionId).value);
    CHECK(!isDifferent());

    auto* filter = panel.FindInValue<ui::CheckBox>({LayersRoot, Moss, BlendAsset});
    REQUIRE(filter != nullptr);
    REQUIRE(filter->PerformAccessibleAction(ui::AccessibleAction::Toggle, {}));
    CHECK(bench.Stack().layers[MossLayer].restrictsBlend);
    CHECK(!bench.Stack().layers[MossLayer].restrictsLayer);

    // Save Child는 칸의 마지막 단추다. 찾을 때마다 칸을 새로 만든다.
    usize count = 0;
    while (panel.FindInValue<ui::ActionButton>({LayersRoot, Moss, BlendAsset}, count) != nullptr) {
        ++count;
    }

    REQUIRE(count > 0);
    REQUIRE(LayersPanel::Press(
        panel.FindInValue<ui::ActionButton>({LayersRoot, Moss, BlendAsset}, count - 1)));
    CHECK(panel.layerChildren == 1 && panel.childLayer == MossLayerId);
    CHECK(panel.childSlot == MaterialLayerSlot::Blend);
}

// 탭이 열린 채 읽기 전용이 되면 단추가 꺼지고, 풀리면 다시 켜진다.
TEST(MaterialInstanceDetailsLayers_FollowsReadOnly) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    MaterialLayerHeader* header = layers.Header(Moss);
    REQUIRE(header != nullptr && header->EyeButton()->IsEnabled());
    for (const bool isReadOnly : {true, false}) {
        bench.instances->Document().SetReadOnly(isReadOnly);
        panel.details->Update();
        header = layers.Header(Moss);
        REQUIRE(header != nullptr);
        CHECK(header->EyeButton()->IsEnabled() == !isReadOnly);
        CHECK(header->RemoveButton()->IsEnabled() == !isReadOnly);
        auto* add = panel.FindInRow<ui::Button>({LayersRoot, LayersRoot});
        REQUIRE(add != nullptr);
        CHECK(add->IsEnabled() == !isReadOnly);
    }
}

// 스택이 없으면 까닭만 보인다.
TEST(MaterialInstanceDetailsLayers_WithoutAStack) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    CHECK(panel.Lists(panel.Find({LayersRoot}),
                      {"Add a Material Attribute Layers parameter to the parent to see its layers "
                       "here."}));
}

// 깨진 스택은 까닭과 되돌리는 화살표만 있다. 되돌리면 부모의 레이어가 보인다.
TEST(MaterialInstanceDetailsLayers_BrokenStackCanBeReset) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok);
    ObjectRegistry& registry = bench.set->Registry();
    const ObjectHandle child = RepresentativeOf(*bench.set, ChildInstanceId);
    REQUIRE(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        auto at = registry.AddElement(bench.set->Access(), child, value.layers);
        if (!at) {
            return false;
        }

        value.layers[at.Value()].linkState = MaterialLayerLinkState::Uninitialized;
        value.overridesLayerStack = true;
        return true;
    }));
    (void)bench.Start();
    REQUIRE(bench.instances);
    LayersPanel layers(bench);
    DetailsPanel& panel = layers.panel;
    REQUIRE(panel.ready);
    CHECK(panel.Lists(panel.Find({LayersRoot}),
                      {LayersRoot, "The layers could not be read (CorruptData)."}));
    auto* add = panel.FindInRow<ui::Button>({LayersRoot, LayersRoot});
    REQUIRE(add != nullptr);
    CHECK(!add->IsEnabled());
    REQUIRE(
        LayersPanel::Press(panel.FindInRow<ui::ResetToDefaultButton>({LayersRoot, LayersRoot})));
    CHECK(panel.Lists(panel.Find({LayersRoot}), {LayersRoot, Moss, Background}));
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
