#pragma once

#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <ObjectSerialization/StructRecord.h>

// 시험 머티리얼에 놓는 레이어 노드다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_layer_test {

using namespace rocks;

// 노드의 레이어 하나다. 아래(배경)부터 준다.
struct NodeLayer {
    Guid id{};
    StringView name{};
    AssetId layer{};
    AssetId blend{};
};

// material의 그래프에 레이어 노드 하나를 이어지지 않은 채 더한다. 기록은 없다. properties는 종류의
// 속성이고 레이어는 이 함수가 채운다.
template <class Properties>
bool AddLayerNodeOf(asset_test::AssetEnv& env, EditorPackageSet& set, ObjectHandle material,
                    StringView typeName, Properties& properties,
                    Span<const NodeLayer> layers) noexcept {
    ObjectRegistry& registry = set.Registry();
    for (const NodeLayer& from : layers) {
        material::LayerStackLayer layer(registry.ObjectAllocator());
        layer.layerId = from.id;
        layer.layer.assetId = from.layer;
        layer.blend.assetId = from.blend;
        if (!layer.displayName.TryAssign(from.name) ||
            !properties.defaultLayers.layers.TryPushBack(Move(layer))) {
            return false;
        }
    }

    auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
    auto type = env.names.TryIntern(typeName);
    if (!lease || !type) {
        return false;
    }

    auto saved =
        SaveStructRecord(env.allocator, registry, set.Access(), lease.Value(), &properties);
    return saved &&
           asset_test::WithBorrow<Material>(registry, material, [&](Material& value) noexcept {
               nodegraph::GraphNode node(registry.ObjectAllocator());
               node.id = Guid{0x4d4a, 2};
               node.type = type.Value();
               node.typeSchemaVersion = 1;
               return node.properties.bytes.TryAppend(saved.Value().View()) &&
                      !value.graph.graphs.IsEmpty() &&
                      value.graph.graphs[0].nodes.TryPushBack(Move(node));
           });
}

// Material Attribute Layers 노드다.
inline bool AddLayerNode(asset_test::AssetEnv& env, EditorPackageSet& set, ObjectHandle material,
                         Span<const NodeLayer> layers) noexcept {
    material::AttributeLayersProperties properties(set.Registry().ObjectAllocator());
    return AddLayerNodeOf(env, set, material, "Material.AttributeLayers", properties, layers);
}

// 레이어에 available만 쓸 수 있는 Material Layer Stack 노드다.
inline bool AddLayerStackNode(asset_test::AssetEnv& env, EditorPackageSet& set,
                              ObjectHandle material, Span<const NodeLayer> layers,
                              AssetId available) noexcept {
    material::LayerStackProperties properties(set.Registry().ObjectAllocator());
    material::MaterialAssetReference reference;
    reference.assetId = available;
    return properties.availableLayers.TryPushBack(reference) &&
           AddLayerNodeOf(env, set, material, "Material.LayerStack", properties, layers);
}

} // namespace material_layer_test

#endif // ROCKS_WITH_EDITOR_DATA
