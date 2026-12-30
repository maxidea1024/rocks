#include "../Private/Overview/MaterialTextureUsage.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 텍스처마다 쓰인 수를 세는 시험이다(Docs/Design/MaterialEditor 13.5절 MED75): 그래프와 함수 안,
// 부르는 노드마다 세기, 돌아서 부르는 함수, 레이어, 읽지 못하는 함수, 텍스처 없는 노드, 다시 셀 때.
#if ROCKS_WITH_EDITOR_DATA

namespace material_texture_usage_tests_file {

using namespace material_node_assets_test;
using editor::MaterialTextureUsage;
using editor::MaterialTextureUse;

namespace {

constexpr StringView UsageSampleType = "Material.TextureSample";
constexpr StringView UsageCallType = "Material.FunctionCall";
constexpr StringView UsageLayersType = "Material.AttributeLayers";
constexpr Guid FirstSample{0x5455, 1};
constexpr Guid LastSample{0x5455, 2};
constexpr Guid MaskSample{0x5455, 3};
constexpr Guid LooseSample{0x5455, 4};
constexpr Guid TextureObject{0x5455, 5};
constexpr Guid ExtraNode{0x5455, 6};
constexpr Guid InnerSample{0x5455, 10};
constexpr Guid InnerCall{0x5455, 11};
constexpr Guid MissingSample{0x5455, 12};

struct UsageBench {
    UsageBench() noexcept
        : usage(bench.env.allocator, {.assets = *bench.assets,
                                      .packages = *bench.set,
                                      .index = bench.project.index,
                                      .catalog = bench.catalog.Catalog(),
                                      .registry = bench.catalog.Registry()}),
          uses(bench.env.allocator) {
    }

    // texture를 읽는 노드의 Record다(null이면 텍스처가 없다).
    Array<uint8> Texture(StringView type, AssetId texture) noexcept {
        Array<uint8> out(bench.env.allocator);
        CHECK(bench.WithReference(bench.Intern(type), bench.Record(type).View(), "texture", texture,
                                  out));
        return out;
    }

    bool Add(Guid id, StringView type, const Array<uint8>& properties) noexcept {
        GraphCommandList list(bench.env.allocator);
        return bench.AddNode(list, id, type, properties) && bench.Apply(list);
    }

    bool AddSample(Guid id, AssetId texture) noexcept {
        return Add(id, UsageSampleType, Texture(UsageSampleType, texture));
    }

    // 지금 두 호출이 부르는 첫 함수를 지워 그래프의 노드만 남긴다.
    bool RemoveCalls() noexcept {
        GraphCommandList list(bench.env.allocator);
        const Guid calls[] = {CallNode, NextCallNode};
        return list.RemoveNodes(NodeAssetsGraph, calls) && bench.Apply(list);
    }

    // function 함수의 그래프에 노드를 더한다.
    bool AddInside(uint64 function, Guid id, StringView type,
                   const Array<uint8>& properties) noexcept {
        return WithBorrow<MaterialFunction>(
            bench.set->Registry(), RepresentativeOf(*bench.set, function),
            [&](MaterialFunction& value) noexcept {
                GraphNode node(bench.set->Registry().ObjectAllocator());
                node.id = id;
                node.type = bench.Intern(type);
                node.typeSchemaVersion = 1;
                return node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                       value.graph.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
            });
    }

    Array<uint8> Call(uint64 function) noexcept {
        Array<uint8> out(bench.env.allocator);
        CHECK(bench.WithReference(bench.Intern(UsageCallType), bench.Record(UsageCallType).View(),
                                  "materialFunction", FixedId(function), out));
        return out;
    }

    // 레이어 하나의 Record다.
    Array<uint8> Layer(AssetId function, AssetId blend) noexcept {
        NodePropertyWriter writer(bench.env.allocator,
                                  GeneratedType<material::LayerStackLayer>::Schema());
        const TypeSchema& schema = GeneratedType<material::MaterialAssetReference>::Schema();
        const auto write = [&](StringView field, AssetId asset) noexcept {
            NodePropertyWriter reference(bench.env.allocator, schema);
            CHECK(reference.WriteGuid("assetId", asset.value));
            auto bytes = reference.Finish();
            CHECK(bytes && writer.WriteRecord(field, schema, bytes.Value().View()));
        };
        write("layer", function);
        write("blend", blend);
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(bench.env.allocator);
    }

    Array<uint8> Layers(Span<const Array<uint8>> layers) noexcept {
        const TypeSchema& defaults = GeneratedType<material::LayerStackDefaults>::Schema();
        NodePropertyWriter list(bench.env.allocator, defaults);
        CHECK(list.WriteRecordArray("layers", GeneratedType<material::LayerStackLayer>::Schema(),
                                    layers));
        auto stack = list.Finish();
        NodePropertyWriter writer(
            bench.env.allocator,
            bench.catalog.Catalog().Find(bench.Intern(UsageLayersType))->propertiesSchema());
        CHECK(stack && writer.WriteRecord("defaultLayers", defaults, stack.Value().View()));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(bench.env.allocator);
    }

    bool Count() noexcept {
        return usage.Count(bench.mutator->View(), uses).IsOk();
    }

    // key의 수다(없으면 0).
    uint32 CountOf(Guid key) const noexcept {
        for (const MaterialTextureUse& use : uses) {
            if (use.key == key) {
                return use.count;
            }
        }

        return 0;
    }

    NodeAssetsBench bench;
    MaterialTextureUsage usage;
    Array<MaterialTextureUse> uses;
};

} // namespace

// 텍스처마다 한 줄이고 적은 수부터 선다. 함수 안의 노드는 부르는 노드마다 센다. 서로 부르는
// 함수에서도 끝난다. Texture Object는 읽는 노드가 아니다.
TEST(MaterialTextureUsage_CountsThroughFunctions) {
    UsageBench bench;
    REQUIRE(bench.bench.ok);
    REQUIRE(bench.AddSample(FirstSample, FixedId(NormalTextureId)));
    REQUIRE(bench.AddSample(LastSample, FixedId(NormalTextureId)));
    REQUIRE(bench.AddSample(MaskSample, FixedId(MaskTextureId)));
    REQUIRE(bench.AddSample(LooseSample, AssetId{}));
    REQUIRE(bench.Add(TextureObject, "Material.TextureObject",
                      bench.Texture("Material.TextureObject", FixedId(MaskTextureId))));
    // 문서에는 첫 함수를 부르는 노드가 둘이다. 첫 함수와 둘째 함수는 서로 부른다.
    REQUIRE(bench.AddInside(FirstFunctionId, InnerSample, UsageSampleType,
                            bench.Texture(UsageSampleType, FixedId(MaskTextureId))));
    REQUIRE(
        bench.AddInside(FirstFunctionId, InnerCall, UsageCallType, bench.Call(SecondFunctionId)));
    REQUIRE(bench.AddInside(SecondFunctionId, InnerSample, UsageSampleType,
                            bench.Texture(UsageSampleType, FixedId(CubeTextureId))));
    REQUIRE(
        bench.AddInside(SecondFunctionId, InnerCall, UsageCallType, bench.Call(FirstFunctionId)));

    REQUIRE(bench.Count());
    REQUIRE(bench.uses.Size() == 4u);
    const MaterialTextureUse& loose = bench.uses[0];
    CHECK(loose.key == LooseSample && loose.count == 1u && !loose.name.IsEmpty());
    REQUIRE(loose.node.HasValue());
    CHECK(loose.node->node == LooseSample && loose.node->graph == NodeAssetsGraph);

    const MaterialTextureUse& normal = bench.uses[1];
    CHECK(normal.name.View() == StringView("T_Normal") && normal.count == 2u);
    CHECK(normal.key == FixedId(NormalTextureId).value);
    REQUIRE(normal.node.HasValue());
    CHECK(normal.node->node == LastSample);

    // 함수 안에만 있는 텍스처는 보일 노드가 없다.
    const MaterialTextureUse& sky = bench.uses[2];
    CHECK(sky.name.View() == StringView("T_Sky") && sky.count == 2u && !sky.node.HasValue());
    const MaterialTextureUse& mask = bench.uses[3];
    CHECK(mask.name.View() == StringView("T_Mask") && mask.count == 3u);
    REQUIRE(mask.node.HasValue());
    CHECK(mask.node->node == MaskSample);
}

// 함수 인스턴스는 부모의 그래프를 센다. 읽지 못하는 함수는 건너뛰고 나머지를 센다. 색인에 없는
// 텍스처는 노드마다 한 줄이다.
TEST(MaterialTextureUsage_SkipsUnreadableFunctions) {
    UsageBench bench;
    REQUIRE(bench.bench.ok && bench.RemoveCalls());
    REQUIRE(bench.AddInside(SecondFunctionId, InnerSample, UsageSampleType,
                            bench.Texture(UsageSampleType, FixedId(CubeTextureId))));
    REQUIRE(bench.Add(ExtraNode, UsageCallType, bench.Call(FunctionInstanceId)));
    REQUIRE(bench.Add(InnerCall, UsageCallType, bench.Call(LooseInstanceId)));
    REQUIRE(bench.Add(TextureObject, UsageCallType, bench.Call(AbsentAssetId)));
    REQUIRE(bench.AddSample(MissingSample, FixedId(AbsentAssetId)));
    REQUIRE(bench.Count());
    CHECK(bench.uses.Size() == 2u);
    CHECK(bench.CountOf(FixedId(CubeTextureId).value) == 1u);
    CHECK(bench.CountOf(MissingSample) == 1u);
}

// 레이어와 혼합 함수가 하나하나 부르는 것이다. 첫 레이어의 혼합은 쓰이지 않는다.
TEST(MaterialTextureUsage_CountsLayers) {
    UsageBench bench;
    REQUIRE(bench.bench.ok && bench.RemoveCalls());
    REQUIRE(bench.AddInside(FirstFunctionId, InnerSample, UsageSampleType,
                            bench.Texture(UsageSampleType, FixedId(MaskTextureId))));
    REQUIRE(bench.AddInside(SecondFunctionId, InnerSample, UsageSampleType,
                            bench.Texture(UsageSampleType, FixedId(CubeTextureId))));
    const Array<uint8> layers[] = {bench.Layer(FixedId(FirstFunctionId), FixedId(SecondFunctionId)),
                                   bench.Layer(FixedId(FirstFunctionId), FixedId(SecondFunctionId)),
                                   bench.Layer(FixedId(FirstFunctionId), AssetId{})};
    REQUIRE(bench.Add(ExtraNode, UsageLayersType, bench.Layers(layers)));
    REQUIRE(bench.Count());
    CHECK(bench.CountOf(FixedId(MaskTextureId).value) == 3u);
    CHECK(bench.CountOf(FixedId(CubeTextureId).value) == 1u);
}

// 부르는 함수를 고치면 다시 세야 한다. 부르지 않는 함수는 상관없다.
TEST(MaterialTextureUsage_SeesChangedFunctions) {
    UsageBench bench;
    REQUIRE(bench.bench.ok);
    REQUIRE(bench.Count());
    CHECK(!bench.usage.HasChanges());
    REQUIRE(bench.bench.set->MarkDirty(FixedId(SecondFunctionId)));
    CHECK(!bench.usage.HasChanges());
    REQUIRE(bench.bench.set->MarkDirty(FixedId(FirstFunctionId)));
    CHECK(bench.usage.HasChanges());
    REQUIRE(bench.Count());
    CHECK(!bench.usage.HasChanges());
}

} // namespace material_texture_usage_tests_file

#endif
