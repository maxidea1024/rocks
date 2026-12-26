#include "../Private/Layers/MaterialLayerNode.h"
#include "MaterialLayerTestBench.h"

#include <Base/Compiler.h>
#include <MaterialCook/MaterialLayerNodePlace.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 레이어 노드에 스택을 쓰는 시험이다(Docs/Design/MaterialEditor 15.8절).
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

// 바탕 머티리얼의 유효 스택이다.
bool ReadBaseStack(LayerInstanceBench& bench, MaterialLayerStackView& out) noexcept {
    const Result<bool> read =
        ReadMaterialLayerStack(bench.set->Registry(), bench.set->Access(),
                               RepresentativeOf(*bench.set, BaseMaterialId), out);
    return read && read.Value();
}

// record의 레이어가 stack과 같은지다.
bool HasSameLayers(Allocator& allocator, Span<const uint8> record, const TypeSchema& schema,
                   const MaterialLayerStackView& stack) noexcept {
    auto reader = NodePropertyReader::Open(allocator, record, schema);
    if (!reader) {
        return false;
    }

    auto defaults = reader.Value().OpenStruct(
        "defaultLayers", GeneratedType<material::LayerStackDefaults>::Schema());
    if (!defaults) {
        return false;
    }

    auto layers = defaults.Value().OpenStructArray(
        "layers", GeneratedType<material::LayerStackLayer>::Schema());
    if (!(layers && layers.Value().Count() == stack.layers.Size())) {
        return false;
    }

    const TypeSchema& referenceSchema = GeneratedType<material::MaterialAssetReference>::Schema();
    for (usize index = 0; index < stack.layers.Size(); ++index) {
        const MaterialLayerView& expected = stack.layers[index];
        auto layer = layers.Value().Element(index);
        if (!layer) {
            return false;
        }

        const auto id = layer.Value().ReadGuid("layerId", Guid{});
        const auto isVisible = layer.Value().ReadBool("visible", true);
        auto function = layer.Value().OpenStruct("layer", referenceSchema);
        auto blend = layer.Value().OpenStruct("blend", referenceSchema);
        if (!(id && isVisible && function && blend)) {
            return false;
        }

        const auto functionId = function.Value().ReadGuid("assetId", Guid{});
        const auto blendId = blend.Value().ReadGuid("assetId", Guid{});
        if (!(functionId && blendId)) {
            return false;
        }

        if (!(id.Value() == expected.value.layerId && isVisible.Value() == expected.value.visible &&
              functionId.Value() == expected.value.layer &&
              blendId.Value() == expected.value.blend)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 읽은 스택을 그대로 쓰면 레이어가 같고, 다시 써도 byte가 그대로다. 저장된 record와는 기본값을
// 적는 방식이 달라 byte로 견주지 않는다.
TEST(MaterialLayerNode_WritesWhatItReads) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok);
    MaterialLayerStackView stack(bench.env.allocator);
    REQUIRE(ReadBaseStack(bench, stack) && stack.layers.Size() == 2);
    const Name type = bench.Intern(AttributeLayersNodeTypeName);
    bool isSame = false;
    REQUIRE(WithBorrow<Material>(
        bench.set->Registry(), RepresentativeOf(*bench.set, BaseMaterialId),
        [&](Material& material) noexcept {
            for (const GraphNode& node : material.graph.graphs[0].nodes) {
                if (!(node.type == type)) {
                    continue;
                }

                const auto written = editor::ReplaceMaterialNodeLayers(
                    bench.env.allocator, node.properties.bytes.View(),
                    GeneratedType<material::AttributeLayersProperties>::Schema(), stack);
                if (!written) {
                    continue;
                }

                const TypeSchema& schema =
                    GeneratedType<material::AttributeLayersProperties>::Schema();
                const auto again = editor::ReplaceMaterialNodeLayers(
                    bench.env.allocator, written.Value().View(), schema, stack);
                isSame = again && again.Value() == written.Value() &&
                         HasSameLayers(bench.env.allocator, written.Value().View(), schema, stack);
            }

            return true;
        }));
    CHECK(isSame);
}

// Layer Stack 노드의 다른 속성은 그대로다.
TEST(MaterialLayerNode_KeepsTheOtherFields) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok);
    Allocator& allocator = bench.env.allocator;
    const TypeSchema& schema = GeneratedType<material::LayerStackProperties>::Schema();
    const TypeSchema& referenceSchema = GeneratedType<material::MaterialAssetReference>::Schema();
    NodePropertyWriter reference(allocator, referenceSchema);
    REQUIRE(reference.WriteGuid("assetId", FixedId(NextFunctionId).value));
    const auto allowed = reference.Finish();
    NodePropertyWriter writer(allocator, schema);
    REQUIRE(allowed && writer.WriteRecordArray("availableLayers", referenceSchema,
                                               Span<const Array<uint8>>(&allowed.Value(), 1)));
    const auto before = writer.Finish();
    MaterialLayerStackView stack(allocator);
    REQUIRE(before && ReadBaseStack(bench, stack));
    REQUIRE(editor::SetMaterialLayerVisible(stack, 1, false));

    const auto after =
        editor::ReplaceMaterialNodeLayers(allocator, before.Value().View(), schema, stack);
    REQUIRE(after);
    auto reader = NodePropertyReader::Open(allocator, after.Value().View(), schema);
    REQUIRE(reader);
    auto available = reader.Value().OpenStructArray("availableLayers", referenceSchema);
    REQUIRE(available);
    CHECK(available.Value().Count() == 1);
    auto defaults = reader.Value().OpenStruct(
        "defaultLayers", GeneratedType<material::LayerStackDefaults>::Schema());
    REQUIRE(defaults);
    auto layers = defaults.Value().OpenStructArray(
        "layers", GeneratedType<material::LayerStackLayer>::Schema());
    REQUIRE(layers && layers.Value().Count() == 2);
    auto moss = layers.Value().Element(1);
    REQUIRE(moss);
    const auto id = moss.Value().ReadGuid("layerId", Guid{});
    const auto isVisible = moss.Value().ReadBool("visible", true);
    CHECK(id && id.Value() == MossLayerId);
    CHECK(isVisible && !isVisible.Value());
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
