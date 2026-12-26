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
#include <ObjectSerialization/StructRecord.h>

// 시험 머티리얼에 놓는 레이어 노드(Material Attribute Layers)다.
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

// material의 그래프에 레이어 노드 하나를 이어지지 않은 채 더한다. 기록은 없다.
inline bool AddLayerNode(asset_test::AssetEnv& env, EditorPackageSet& set, ObjectHandle material,
                         Span<const NodeLayer> layers) noexcept {
    ObjectRegistry& registry = set.Registry();
    material::AttributeLayersProperties properties(registry.ObjectAllocator());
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

    auto lease = env.types.AcquireValueType(
        GeneratedType<material::AttributeLayersProperties>::Id(), TypeKind::Struct);
    auto type = env.names.TryIntern("Material.AttributeLayers");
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

} // namespace material_layer_test

#endif // ROCKS_WITH_EDITOR_DATA
