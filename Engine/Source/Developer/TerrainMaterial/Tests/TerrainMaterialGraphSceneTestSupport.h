#pragma once

#include "TerrainCombinationSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 패키지 집합에서 연 머티리얼의 그래프를 바꾸며 읽는 시험 장면이다(Docs/Design/Terrain 7.9.6절,
// 8.9.6절, 6.8.2절). 칠 layer 이름, 구멍 노드, grass 출력의 시험이 함께 쓴다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
inline constexpr usize LayerFunctionSlot = 3;
inline constexpr uint64 LayerNodeSpace = 0x7e44a1;
inline constexpr Guid LayerStackEntryId{LayerNodeSpace, 200};
inline constexpr Guid RootLayersNodeId{LayerNodeSpace, 201};

// 원본 머티리얼을 열어 그 그래프를 바꾸는 장면이다. 함수 "FunctionLayer"는 칠 layer "Snow"와 구멍
// 노드를 쓴다.
struct MaterialGraphScene : CombinationScene {
    MaterialGraphScene() noexcept {
        ready = ready && RegisterTerrainMaterialTypes(Env().modules) && WriteFunction() &&
                set.Open(asset_test::FixedId(CombinationParentId));
        Scene().editing = &set.Registry();
        root = editor_set_test::RepresentativeOf(set, MaterialIdValue);
        parent = editor_set_test::RepresentativeOf(set, CombinationParentId);
        ready = ready && !root.IsNull() && !parent.IsNull();
    }

    ProcessorScene& Scene() noexcept {
        return source.variants.scene;
    }

    Name Intern(StringView text) noexcept {
        auto name = Scene().Editing().Names()->TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool WriteFunction() noexcept {
        const ObjectHandle function =
            Scene().MakeAsset<MaterialFunction>(FunctionIdValue, LayerFunctionSlot);
        const bool isBuilt = asset_test::WithBorrow<MaterialFunction>(
            source.Registry(), function, [&](MaterialFunction& value) noexcept {
                value.graph.domain = Intern("MaterialFunction");
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(source.Registry().ObjectAllocator());
                main.id = FunctionGraphId;
                return value.graph.graphs.TryPushBack(Move(main)) &&
                       AddParameter<TerrainLayerWeightProperties>(
                           value.graph, TerrainLayerWeightNodeType, "Snow") &&
                       AddMask(value.graph);
            });
        if (!isBuilt) {
            return false;
        }

        const Array<uint8> bytes = asset_test::Write(Memory(), source.Registry(),
                                                     Scene().packages[LayerFunctionSlot].Handle(),
                                                     asset_test::EditorOptions());
        return !bytes.IsEmpty() && project.files.AddFile("FunctionLayer.rasset", bytes.View()) &&
               project.Rebuild();
    }

    template <typename Properties>
    bool AddParameter(nodegraph::GraphDocument& graph, StringView type, StringView name) noexcept {
        Properties properties;
        properties.parameterName = Intern(name);
        return Scene().AddNode(graph, Guid{LayerNodeSpace, ++nodes}, type, &properties);
    }

    // 연결하지 않은 구멍 노드를 더한다. 속성이 없는 노드다.
    bool AddMask(nodegraph::GraphDocument& graph) noexcept {
        const TerrainLayerWeightProperties* none = nullptr;
        return Scene().AddNode(graph, Guid{LayerNodeSpace, ++nodes}, TerrainVisibilityMaskNodeType,
                               none);
    }

    // 루트 그래프에 머티리얼 layer 노드를 더한다. 이 노드가 없으면 instance가 덮은 layer는
    // 무시된다.
    bool AddRootLayers(Span<const material::LayerStackLayer> layers) noexcept {
        return EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
            material::AttributeLayersProperties properties(Memory());
            for (const material::LayerStackLayer& source : layers) {
                material::LayerStackLayer layer(Memory());
                layer.layerId = source.layerId;
                layer.layer = source.layer;
                layer.blend = source.blend;
                layer.visible = source.visible;
                if (!properties.defaultLayers.layers.TryPushBack(Move(layer))) {
                    return false;
                }
            }

            return Scene().AddNode(graph, RootLayersNodeId, "Material.AttributeLayers",
                                   &properties);
        });
    }

    // parent의 머티리얼 layer 하나를 함수 "FunctionLayer"로 덮는다. 루트의 layer 노드는 비어 있다.
    bool OverrideLayers() noexcept {
        ObjectRegistry& registry = set.Registry();
        if (!AddRootLayers({}) || !set.Open(asset_test::FixedId(FunctionIdValue))) {
            return false;
        }

        const ObjectHandle function = editor_set_test::RepresentativeOf(set, FunctionIdValue);
        return !function.IsNull() &&
               asset_test::WithBorrow<MaterialInstance>(
                   registry, parent, [&](MaterialInstance& value) noexcept {
                       const ObjectAccessContext access = set.Access();
                       auto at = registry.AddElement(access, parent, value.layerStack.layers);
                       if (!at) {
                           return false;
                       }

                       MaterialLayerEntry& layer = value.layerStack.layers[at.Value()];
                       layer.layerId = LayerStackEntryId;
                       value.overridesLayerStack = true;
                       return registry
                           .SetElementReference(access, parent, value.layerStack.layers, at.Value(),
                                                layer.layer, function)
                           .IsOk();
                   });
    }

    // 루트 그래프가 함수 "FunctionLayer"를 부른다.
    bool CallFunction(nodegraph::GraphDocument& graph) noexcept {
        material::FunctionCallProperties call(set.Registry().ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(FunctionIdValue);
        return Scene().AddNode(graph, CallNodeId, "Material.FunctionCall", &call);
    }

    bool AddBlend(nodegraph::GraphDocument& graph, Span<const StringView> names) noexcept {
        TerrainLayerBlendProperties properties(Memory());
        for (const StringView name : names) {
            TerrainBlendLayer layer;
            layer.id = Guid{LayerNodeSpace, ++nodes};
            layer.layerName = name.IsEmpty() ? Name{} : Intern(name);
            if (!properties.layers.TryPushBack(layer)) {
                return false;
            }
        }

        return Scene().AddNode(graph, Guid{LayerNodeSpace, ++nodes}, TerrainLayerBlendNodeType,
                               &properties);
    }

    template <typename Edit>
    bool EditRoot(Edit&& edit) noexcept {
        return asset_test::WithBorrow<Material>(
            set.Registry(), root, [&](Material& value) noexcept { return edit(value.graph); });
    }

    ObjectHandle root{};
    ObjectHandle parent{};
    uint64 nodes = 0;
};
#endif

} // namespace rocks::material_cook_test
