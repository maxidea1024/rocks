#include "../Private/Instances/MaterialCheckGraph.h"
#include "../Private/Layers/MaterialLayerHeader.h"
#include "../Private/Layers/MaterialLayersTab.h"
#include "MaterialInstanceDetailsTestPanel.h"
#include "MaterialLayerTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphSessionModel.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <NodeGraphTools/GraphActions.h>
#include <ObjectSerialization/StructRecord.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>

// 머티리얼 창의 Layer Parameters 탭 시험이다(Docs/Design/MaterialEditor 15.8절 "머티리얼 창"): 처음
// 보일 때 열기, 노드에 쓰기와 undo, 고칠 수 없는 파라미터, Layer Stack의 목록, 읽기 전용, 노드가
// 없을 때.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialLayerHeader;
using editor::MaterialLayersTab;

constexpr StringView LayersTabRoot = "Material Layers";
constexpr StringView LayersTabMoss = "Moss";
constexpr StringView LayersTabBackground = "Background";
constexpr StringView NewLayerName = "Layer 2";
constexpr usize LayersTabMossLayer = 1;

// 바탕 머티리얼을 연 문서와 그래프 모델, 그 위의 탭이다. 소멸: 탭 → 모델 → 그래프 명령·표 → 보기.
struct LayersTabBench : LayerInstanceBench {
    LayersTabBench() noexcept : panel(env.allocator), tab(env.allocator) {
    }

    // material을 고치기 시작한다.
    bool Open(uint64 id = BaseMaterialId) noexcept {
        Allocator& allocator = env.allocator;
        if (!ok || !panel.shaper || !MakeCanonical(id)) {
            return false;
        }

        auto opened = editing->OpenDocument(FixedId(id));
        auto madeGraphs =
            UniquePtr<editor::GraphEditing>::TryMake(allocator, allocator, *editing, documents);
        if (!opened || !madeGraphs || !madeGraphs.Value()->Start()) {
            return false;
        }

        document = opened.Value();
        graphs = Move(madeGraphs.Value());
        auto madeCommands = UniquePtr<editor::GraphCommands>::TryMake(allocator, *graphs);
        auto session =
            graphs->Open(document->Id(), RepresentativeOf(*set, id),
                         editor::MakeGraphBinding<Material, &Material::graph, &Material::layout>(
                             catalog.MutableRegistry(), "graph", "layout"));
        if (!madeCommands || !session) {
            return false;
        }

        graphCommands = Move(madeCommands.Value());
        auto madeModel = editor::GraphSessionModel::TryMake(
            allocator, *graphs, *session.Value(), *graphCommands, commands, document->Id());
        if (!madeModel) {
            return false;
        }

        model = Move(madeModel.Value());
        editor::MaterialLayersTabArgs args;
        args.details.allocator = &allocator;
        args.details.document = document;
        args.details.commands = &commands;
        args.details.shaper = panel.shaper;
        args.makeDetails = panel.Factory();
        args.packages = set.Get();
        args.catalog = &catalog;
        args.material = RepresentativeOf(*set, id);
        args.asset = FixedId(id);
        args.model = model;
        args.applied = &applied;
        args.rejected = MaterialInstanceEditing::RejectedHandler::CreateLambda(
            [this](StringView, ErrorCode) noexcept { ++rejections; });
        return tab.Start(Move(args)).IsOk();
    }

    // 시험대는 노드를 더한 차례로 두고 자리를 주지 않는다. 문서는 노드마다 자리가 있고 저장할 수
    // 있는 차례여야 한다.
    bool MakeCanonical(uint64 id) noexcept {
        return WithBorrow<Material>(
            set->Registry(), RepresentativeOf(*set, id), [&](Material& material) noexcept {
                for (const GraphNode& node : material.graph.graphs[0].nodes) {
                    if (nodegraph::FindNodeLayout(material.layout, material.graph.graphs[0].id,
                                                  node.id) != nullptr) {
                        continue;
                    }

                    nodegraph::NodeLayout place(set->Registry().ObjectAllocator());
                    place.node = node.id;
                    if (!material.layout.graphs[0].nodes.TryPushBack(Move(place))) {
                        return false;
                    }
                }

                editor::MaterialCheckGraph graph(env.allocator, catalog, env.names, material.graph,
                                                 material.layout);
                return graph.Finish().IsOk();
            });
    }

    // 바탕 머티리얼의 레이어 노드를, 배경 하나가 있고 BaseFunction만 고르게 하는 Layer Stack으로
    // 바꾼다.
    bool UseLayerStack() noexcept {
        ObjectRegistry& registry = set->Registry();
        material::LayerStackProperties properties(registry.ObjectAllocator());
        material::LayerStackLayer layer(registry.ObjectAllocator());
        layer.layerId = editor::MaterialBackgroundLayerId;
        layer.layer.assetId = FixedId(BaseFunctionId);
        material::MaterialAssetReference listed;
        listed.assetId = FixedId(BaseFunctionId);
        auto lease = env.types.AcquireValueType(GeneratedType<material::LayerStackProperties>::Id(),
                                                TypeKind::Struct);
        if (!lease || !layer.displayName.TryAssign(LayersTabBackground) ||
            !properties.defaultLayers.layers.TryPushBack(Move(layer)) ||
            !properties.availableLayers.TryPushBack(listed)) {
            return false;
        }

        auto saved =
            SaveStructRecord(env.allocator, registry, set->Access(), lease.Value(), &properties);
        const Name attributeLayers = Intern("Material.AttributeLayers");
        return saved &&
               WithBorrow<Material>(
                   registry, RepresentativeOf(*set, BaseMaterialId),
                   [&](Material& material) noexcept {
                       for (GraphNode& node : material.graph.graphs[0].nodes) {
                           if (node.type == attributeLayers) {
                               node.type = Intern("Material.LayerStack");
                               node.properties.bytes.Clear();
                               return node.properties.bytes.TryAppend(saved.Value().View()).IsOk();
                           }
                       }

                       return false;
                   });
    }

    // 탭이 보이는 프레임 하나다.
    bool Draw() noexcept {
        tab.Update(true, true);
        return tab.Editing() != nullptr && panel.shown;
    }

    // 머티리얼에 든 레이어의 수다.
    usize NodeLayerCount() noexcept {
        MaterialLayerStackView stack(env.allocator);
        const auto read = ReadMaterialLayerStack(set->Registry(), set->Access(),
                                                 RepresentativeOf(*set, BaseMaterialId), stack);
        CHECK(read && read.Value());
        return stack.layers.Size();
    }

    bool PressAdd() noexcept {
        ui::Button* add = panel.FindInRow<ui::Button>({LayersTabRoot, LayersTabRoot});
        return add != nullptr && add->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
    }

    InspectorPanel panel;
    UniquePtr<editor::GraphEditing> graphs;
    UniquePtr<editor::GraphCommands> graphCommands;
    SharedPtr<editor::GraphSessionModel> model;
    MaterialLayersTab tab;
    uint32 rejections = 0;
};

} // namespace

// 처음 보일 때까지 만들지 않는다. 같은 레이어를 위부터 보인다.
TEST(MaterialLayersTab_OpensWhenShown) {
    LayersTabBench bench;
    REQUIRE(bench.Open());
    REQUIRE(bench.tab.Panel());
    CHECK(bench.tab.NeedsFrames(true, true));
    CHECK(!bench.tab.NeedsFrames(false, true) && !bench.tab.NeedsFrames(true, false));
    bench.tab.Update(true, false);
    bench.tab.Update(false, true);
    CHECK(bench.tab.Editing() == nullptr && bench.tab.Panel()->ChildCount() == 0);

    REQUIRE(bench.Draw());
    CHECK(bench.tab.Panel()->ChildCount() == 1);
    CHECK(!bench.tab.NeedsFrames(true, true));
    CHECK(bench.panel.Lists(bench.panel.Find({LayersTabRoot}),
                            {LayersTabRoot, LayersTabMoss, LayersTabBackground}));
    CHECK(bench.UndoCount() == 0);
}

// 고친 레이어는 노드에 든다. undo 하나이고, 탭은 되돌리기를 따라간다.
TEST(MaterialLayersTab_WritesTheNode) {
    LayersTabBench bench;
    REQUIRE(bench.Open() && bench.Draw());
    REQUIRE(bench.PressAdd() && bench.Draw());
    CHECK(bench.panel.Lists(bench.panel.Find({LayersTabRoot}),
                            {LayersTabRoot, NewLayerName, LayersTabMoss, LayersTabBackground}));
    CHECK(bench.NodeLayerCount() == 3 && bench.UndoCount() == 1);
    CHECK(bench.editing->History().NextUndoTitle() == "Add a new Layer and a Blend into it");
    for (const MaterialLayerView& layer : bench.tab.Editing()->Layers().own.layers) {
        CHECK(layer.linkState == MaterialLayerLinkState::NotFromParent);
    }

    REQUIRE(bench.commands.Undo(bench.Header(*bench.document)).IsSuccess());
    CHECK(bench.tab.NeedsFrames(true, true));
    REQUIRE(bench.Draw());
    CHECK(bench.panel.Lists(bench.panel.Find({LayersTabRoot}),
                            {LayersTabRoot, LayersTabMoss, LayersTabBackground}));
    CHECK(bench.NodeLayerCount() == 2);
    REQUIRE(bench.commands.Redo(bench.Header(*bench.document)).IsSuccess());
    REQUIRE(bench.Draw());
    CHECK(bench.tab.Editing()->Layers().own.layers.Size() == 3);

    auto* header = bench.panel.FindInRow<MaterialLayerHeader>({LayersTabRoot, LayersTabMoss});
    REQUIRE(header != nullptr && header->RemoveButton());
    REQUIRE(header->RemoveButton()->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(bench.NodeLayerCount() == 2 && bench.rejections == 0);
}

// 파라미터는 함수의 기본값이라 볼 수만 있다. 부모와 인스턴스를 다루는 단추가 없다.
TEST(MaterialLayersTab_ValuesAreOnlyShown) {
    LayersTabBench bench;
    REQUIRE(bench.Open() && bench.Draw());
    InspectorPanel& panel = bench.panel;
    CHECK(bench.tab.Editing()->Document().IsReadOnly() && !panel.filter);
    ui::PropertyGridItem item;
    REQUIRE(panel.Source().Describe(panel.Find({LayersTabRoot, LayersTabMoss, "Layer Parameters",
                                                "Scalar Parameter Values", "gloss"}),
                                    item));
    CHECK(!item.enabled && !item.editConditionToggle.HasValue());
    REQUIRE(
        panel.Source().Describe(panel.Find({LayersTabRoot, LayersTabMoss, "Layer Asset"}), item));
    CHECK(!item.customResetVisible);
    CHECK(panel.FindInValue<ui::ActionButton>({LayersTabRoot, LayersTabMoss, "Layer Asset"}) ==
          nullptr);
    CHECK(panel.FindInRow<ui::ResetToDefaultButton>({LayersTabRoot, LayersTabRoot}) == nullptr);
    CHECK(panel.FindInRow<ui::ActionButton>({LayersTabRoot, LayersTabRoot}) == nullptr);
    CHECK(panel.FindInRow<ui::ActionButton>({LayersTabRoot, LayersTabMoss}) == nullptr);
}

// Layer Stack 노드는 자기 목록에 든 함수만 고르게 한다. 레이어를 고쳐도 목록은 남는다.
TEST(MaterialLayersTab_LayerStackLimitsTheChoices) {
    LayersTabBench bench;
    REQUIRE(bench.UseLayerStack() && bench.Open() && bench.Draw());
    const auto isLimited = [&bench]() noexcept {
        const MaterialLayerChoices& choices = bench.tab.Editing()->Layers().choices;
        return choices.isLimited && choices.blends.IsEmpty() && choices.layers.Size() == 1 &&
               choices.layers[0] == FixedId(BaseFunctionId).value;
    };
    CHECK(isLimited());
    CHECK(
        bench.panel.Lists(bench.panel.Find({LayersTabRoot}), {LayersTabRoot, LayersTabBackground}));
    REQUIRE(bench.PressAdd() && bench.Draw());
    CHECK(bench.NodeLayerCount() == 2 && isLimited());
}

TEST(MaterialLayersTab_ReadOnlyMaterial) {
    LayersTabBench bench;
    REQUIRE(bench.Open());
    bench.document->SetReadOnly(true);
    REQUIRE(bench.Draw());
    const auto hide =
        LayerInstanceBench::LayerChange::CreateLambda([](MaterialLayerStackView& stack) noexcept {
            stack.layers[LayersTabMossLayer].value.visible = false;
            return Result<bool>::Success(true);
        });
    CHECK(bench.tab.Editing()->EditLayers("Hide", hide).Error() == ErrorCode::PermissionDenied);
    ui::Button* add = bench.panel.FindInRow<ui::Button>({LayersTabRoot, LayersTabRoot});
    REQUIRE(add != nullptr);
    CHECK(!add->IsEnabled() && bench.UndoCount() == 0);
}

// 레이어 노드가 없으면 까닭만 보인다. 멈춘 탭은 다시 열리지 않는다.
TEST(MaterialLayersTab_WithoutALayerNode) {
    LayersTabBench bench;
    REQUIRE(bench.Open(NextMaterialId) && bench.Draw());
    CHECK(bench.panel.Lists(bench.panel.Find({LayersTabRoot}),
                            {"Add a Material Attribute Layers parameter to see it here."}));
    bench.tab.Stop();
    CHECK(bench.tab.Editing() == nullptr && !bench.panel.shown);
    CHECK(!bench.tab.NeedsFrames(true, true));
    bench.tab.Update(true, true);
    CHECK(bench.tab.Editing() == nullptr);
    bench.tab.Stop();
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
