#include "../Private/GraphTools/MaterialNodeConversion.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <NodeGraphTools/GraphActions.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>

// 머티리얼 노드 바꾸기의 시험이다(Docs/Design/MaterialEditor 13.4절 MED66·MED67).
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_conversion_tests_file {

using namespace material_graph_tools_test;
using editor::BuildMaterialNodeConversion;
using editor::CanConvertMaterialNode;
using editor::MaterialConvertedNode;
using editor::MaterialGraphEditContext;
using editor::MaterialNodeConversion;

namespace {

constexpr StringView VectorParameterType = "Material.VectorParameter";
constexpr StringView DoubleParameterType = "Material.DoubleVectorParameter";
constexpr StringView ConstantType = "Material.Constant";
constexpr uint64 ArrayTextureId = 4320;
constexpr uint64 CubeArrayTextureId = 4321;
constexpr uint64 VolumeTextureId = 4322;
constexpr uint64 SparseTextureId = 4323;

struct ConversionBench : GraphToolsBench {
    ConversionBench() noexcept : converted(nodes.env.allocator) {
    }

    bool Convert(Span<const Guid> chosen, MaterialNodeConversion conversion) noexcept {
        return Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            return BuildMaterialNodeConversion(context, chosen, conversion, *nodes.assets,
                                               converted, list);
        });
    }

    // 바꾼 뒤의 노드 종류다(바뀌지 않았으면 빈 이름).
    Name TypeAfter(Guid before) const noexcept {
        for (const MaterialConvertedNode& entry : converted) {
            const GraphNode* node = entry.before == before ? Find(entry.after) : nullptr;
            if (node != nullptr) {
                return node->type;
            }
        }

        return Name();
    }

    // id 노드의 속성을 읽는다.
    Result<NodePropertyReader> Read(Guid id) noexcept {
        const GraphNode* node = Find(id);
        return node != nullptr ? NodePropertyReader::Open(
                                     nodes.env.allocator, node->properties.bytes.View(),
                                     nodes.catalog.Catalog().Find(node->type)->propertiesSchema())
                               : Result<NodePropertyReader>::Failure(ErrorCode::NotFound);
    }

    float Float(Guid id, StringView field) noexcept {
        auto reader = Read(id);
        auto value =
            reader ? reader.Value().ReadFloat(field, -1.0f) : Result<float>::Success(-2.0f);
        return value ? value.Value() : -3.0f;
    }

    LinearColor Color(Guid id, StringView field) noexcept {
        auto reader = Read(id);
        CHECK(reader);
        auto color = reader ? reader.Value().OpenStruct(field, GeneratedType<LinearColor>::Schema())
                            : Result<NodePropertyReader>::Failure(reader.Error());
        CHECK(color);
        if (!color) {
            return {};
        }

        NodePropertyReader& channels = color.Value();
        return LinearColor(
            channels.ReadFloat("r", 0.0f).Value(), channels.ReadFloat("g", 0.0f).Value(),
            channels.ReadFloat("b", 0.0f).Value(), channels.ReadFloat("a", 0.0f).Value());
    }

    bool HasName(Guid id, StringView name) noexcept {
        auto reader = Read(id);
        auto text = reader ? reader.Value().ReadText("parameterName")
                           : Result<StringView>::Failure(reader.Error());
        return text && text.Value() == name;
    }

    // color를 field에 담은 type 노드를 더한다.
    bool AddColor(Guid id, StringView type, StringView field, const LinearColor& color,
                  StringView name = {}) noexcept {
        Allocator& allocator = nodes.env.allocator;
        const TypeSchema& colorSchema = GeneratedType<LinearColor>::Schema();
        NodePropertyWriter channels(allocator, colorSchema);
        if (!channels.WriteFloat("r", color.r) || !channels.WriteFloat("g", color.g) ||
            !channels.WriteFloat("b", color.b) || !channels.WriteFloat("a", color.a)) {
            return false;
        }

        auto record = channels.Finish();
        NodePropertyWriter writer(
            allocator, nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema());
        if (!record || !writer.WriteRecord(field, colorSchema, record.Value().View()) ||
            (!name.IsEmpty() && !writer.WriteText("parameterName", name))) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && Add(0, id, nodes.Intern(type), bytes.Value().View());
    }

    bool AddFloats(Guid id, StringView type, Span<const StringView> fields,
                   Span<const float> values) noexcept {
        NodePropertyWriter writer(
            nodes.env.allocator,
            nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema());
        for (usize index = 0; index < fields.Size(); ++index) {
            if (!writer.WriteFloat(fields[index], values[index])) {
                return false;
            }
        }

        auto bytes = writer.Finish();
        return bytes && Add(0, id, nodes.Intern(type), bytes.Value().View());
    }

    bool AddFilled(Guid id, StringView type, uint64 texture) noexcept {
        const Array<uint8> properties = nodes.Filled(type, {FixedId(texture), AssetId{}});
        return Add(0, id, nodes.Intern(type), properties.View());
    }

    Array<MaterialConvertedNode> converted;
};

bool Near(const LinearColor& left, const LinearColor& right) noexcept {
    return left.r == right.r && left.g == right.g && left.b == right.b && left.a == right.a;
}

struct ConversionCase {
    StringView from;
    MaterialNodeConversion conversion;
    StringView to;
};

constexpr ConversionCase ConversionCases[] = {
    {"Material.Constant", MaterialNodeConversion::Parameter, "Material.ScalarParameter"},
    {"Material.Constant2", MaterialNodeConversion::Parameter, "Material.VectorParameter"},
    {"Material.Constant3", MaterialNodeConversion::Parameter, "Material.VectorParameter"},
    {"Material.Constant4", MaterialNodeConversion::Parameter, "Material.VectorParameter"},
    {"Material.ComponentMask", MaterialNodeConversion::Parameter,
     "Material.StaticComponentMaskParameter"},
    {"Material.ParticleSubUv", MaterialNodeConversion::Parameter,
     "Material.TextureSampleParameterSubUv"},
    {"Material.TextureSample", MaterialNodeConversion::Parameter,
     "Material.TextureSampleParameter2D"},
    {"Material.TextureObject", MaterialNodeConversion::Parameter,
     "Material.TextureObjectParameter"},
    {"Material.RuntimeVirtualTextureSample", MaterialNodeConversion::Parameter,
     "Material.RuntimeVirtualTextureSampleParameter"},
    {"Material.SparseVolumeTextureSample", MaterialNodeConversion::Parameter,
     "Material.SparseVolumeTextureSampleParameter"},
    {"Material.SparseVolumeTextureObject", MaterialNodeConversion::Parameter,
     "Material.SparseVolumeTextureObjectParameter"},
    {"Material.ScalarParameter", MaterialNodeConversion::Constant, "Material.Constant"},
    {"Material.VectorParameter", MaterialNodeConversion::Constant, "Material.Constant4"},
    {"Material.TextureObjectParameter", MaterialNodeConversion::Constant, "Material.TextureObject"},
    {"Material.SparseVolumeTextureObjectParameter", MaterialNodeConversion::Constant,
     "Material.SparseVolumeTextureObject"},
    {"Material.TextureSample", MaterialNodeConversion::TextureObject, "Material.TextureObject"},
    {"Material.ParticleSubUv", MaterialNodeConversion::TextureObject, "Material.TextureObject"},
    {"Material.SparseVolumeTextureSample", MaterialNodeConversion::TextureObject,
     "Material.SparseVolumeTextureObject"},
    {"Material.TextureObject", MaterialNodeConversion::TextureSample, "Material.TextureSample"},
    {"Material.SparseVolumeTextureObject", MaterialNodeConversion::TextureSample,
     "Material.SparseVolumeTextureSample"},
    {"Material.VectorParameter", MaterialNodeConversion::Double, "Material.DoubleVectorParameter"},
    {"Material.DoubleVectorParameter", MaterialNodeConversion::Float, "Material.VectorParameter"},
};

} // namespace

// 표의 줄마다 새 종류가 생기고 옛 노드가 없어진다.
TEST(MaterialNodeConversion_EveryRow) {
    for (const ConversionCase& entry : ConversionCases) {
        CHECK(CanConvertMaterialNode(entry.from, entry.conversion));
        ConversionBench bench;
        const Guid node = ToolNode(1);
        REQUIRE(bench.ok && bench.Add(0, node, entry.from) && bench.Open());
        CHECK(bench.Convert(Span<const Guid>(&node, 1), entry.conversion));
        CHECK(bench.TypeAfter(node) == bench.nodes.Intern(entry.to));
        CHECK(!bench.Has(node) && bench.Count() == 1);
    }

    CHECK(!CanConvertMaterialNode(ConstantType, MaterialNodeConversion::Constant));
    CHECK(!CanConvertMaterialNode("Material.Add", MaterialNodeConversion::Parameter));
    CHECK(!CanConvertMaterialNode("Material.CurveAtlasRowParameter",
                                  MaterialNodeConversion::Constant));
}

// 상수의 값이 파라미터 기본값이 된다. 없는 칸은 b = 0, a = 1이다.
TEST(MaterialNodeConversion_KeepsValues) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    const Guid nodes[] = {ToolNode(1), ToolNode(2), ToolNode(3), ToolNode(4)};
    const StringView one[] = {"r"};
    const StringView two[] = {"r", "g"};
    const float values[] = {0.25f, 0.5f};
    REQUIRE(bench.AddFloats(nodes[0], ConstantType, one, Span<const float>(values, 1)) &&
            bench.AddFloats(nodes[1], "Material.Constant2", two, values) &&
            bench.AddColor(nodes[2], ColorType, "constant", LinearColor(0.1f, 0.2f, 0.3f, 0.4f)) &&
            bench.AddColor(nodes[3], "Material.Constant4", "constant",
                           LinearColor(0.1f, 0.2f, 0.3f, 0.4f)));
    REQUIRE(bench.Open());
    REQUIRE(bench.Convert(nodes, MaterialNodeConversion::Parameter));
    REQUIRE(bench.converted.Size() == 4);
    CHECK(bench.Float(bench.converted[0].after, "defaultValue") == 0.25f);
    CHECK(Near(bench.Color(bench.converted[1].after, "defaultValue"),
               LinearColor(0.25f, 0.5f, 0.0f, 1.0f)));
    CHECK(Near(bench.Color(bench.converted[2].after, "defaultValue"),
               LinearColor(0.1f, 0.2f, 0.3f, 1.0f)));
    CHECK(Near(bench.Color(bench.converted[3].after, "defaultValue"),
               LinearColor(0.1f, 0.2f, 0.3f, 0.4f)));

    // 다시 상수로 바꾸면 값이 돌아온다.
    const Guid parameters[] = {bench.converted[0].after, bench.converted[3].after};
    REQUIRE(bench.Convert(parameters, MaterialNodeConversion::Constant));
    REQUIRE(bench.converted.Size() == 2);
    CHECK(bench.Float(bench.converted[0].after, "r") == 0.25f);
    CHECK(Near(bench.Color(bench.converted[1].after, "constant"),
               LinearColor(0.1f, 0.2f, 0.3f, 0.4f)));
}

// 함께 바꾼 파라미터의 이름은 서로도, 문서의 것과도 겹치지 않는다. 바꿀 수 없는 노드는 그대로다.
TEST(MaterialNodeConversion_NamesAreUnique) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    const Guid nodes[] = {ToolNode(1), ToolNode(2), ToolNode(3), ToolNode(4)};
    REQUIRE(bench.Add(0, nodes[0], ConstantType) && bench.Add(0, nodes[1], ConstantType) &&
            bench.Add(0, nodes[2], SumType) && bench.Add(0, nodes[3], ColorType));
    REQUIRE(bench.Open());
    REQUIRE(bench.Convert(nodes, MaterialNodeConversion::Parameter));
    REQUIRE(bench.converted.Size() == 3);
    CHECK(bench.HasName(bench.converted[0].after, "Param"));
    CHECK(bench.HasName(bench.converted[1].after, "Param_1"));
    // 종류가 다르면 이름이 같아도 된다(UE와 같다).
    CHECK(bench.HasName(bench.converted[2].after, "Param"));
    CHECK(bench.Has(nodes[2]));
}

// Double과 Float 사이에서는 이름과 값이 그대로다.
TEST(MaterialNodeConversion_DoubleAndBack) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    const Guid node = ToolNode(1);
    const LinearColor color(0.1f, 0.2f, 0.3f, 0.4f);
    REQUIRE(bench.AddColor(node, VectorParameterType, "defaultValue", color, "Tint"));
    REQUIRE(bench.Open());
    REQUIRE(bench.Convert(Span<const Guid>(&node, 1), MaterialNodeConversion::Double));
    CHECK(bench.TypeAfter(node) == bench.nodes.Intern(DoubleParameterType));
    const Guid middle = bench.converted[0].after;
    CHECK(bench.HasName(middle, "Tint"));
    REQUIRE(bench.Convert(Span<const Guid>(&middle, 1), MaterialNodeConversion::Float));
    const Guid last = bench.converted[0].after;
    CHECK(bench.HasName(last, "Tint"));
    CHECK(Near(bench.Color(last, "defaultValue"), color));
}

// 연결은 새 노드를 따라간다. 바뀐 노드 사이의 연결도 남는다. 자리와 설명도 그대로다.
TEST(MaterialNodeConversion_KeepsWiresAndPlace) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    const Guid constant = ToolNode(1);
    const Guid mask = ToolNode(2);
    const Guid sum = ToolNode(3);
    REQUIRE(bench.Add(0, constant, "Material.Constant4") &&
            bench.Add(0, mask, "Material.ComponentMask") && bench.Add(0, sum, SumType) &&
            bench.Wire(0, constant, "Result", mask, "Input") &&
            bench.Wire(0, mask, "Result", sum, "A"));
    NodeLayout& place = bench.layout.graphs[0].nodes[0];
    place.position = {32, 48};
    REQUIRE(place.bubble.TryAssign("Base color"));
    REQUIRE(bench.Open());
    const Guid chosen[] = {constant, mask};
    REQUIRE(bench.Convert(chosen, MaterialNodeConversion::Parameter));
    REQUIRE(bench.converted.Size() == 2);
    const Guid parameter = bench.converted[0].after;
    const Guid maskParameter = bench.converted[1].after;
    CHECK(bench.document.graphs[0].edges.Size() == 2);
    // 벡터 파라미터의 출력에는 Result가 없어 타입이 같은 핀(RGBA)이나 첫 핀으로 간다.
    CHECK(bench.HasWire(maskParameter, "Result", sum, "A"));
    bool isWired = false;
    for (const GraphEdge& edge : bench.document.graphs[0].edges) {
        isWired = isWired || (edge.fromNode == parameter && edge.toNode == maskParameter);
    }

    CHECK(isWired);
    const NodeLayout* moved = FindNodeLayout(bench.layout, NodeAssetsGraph, parameter);
    REQUIRE(moved != nullptr);
    CHECK(moved->position == Vec2(32, 48) && moved->bubble.View() == "Base color");

    // undo 하나로 모두 돌아온다.
    CHECK(bench.model->Undo().IsSuccess());
    CHECK(bench.Has(constant) && bench.Has(mask) && !bench.Has(parameter) &&
          bench.HasWire(constant, "Result", mask, "Input"));
}

// 종류에서 사라진 핀에 이은 연결도 새 노드를 따라가고 그 핀이 남는다.
TEST(MaterialNodeConversion_KeepsWiresToVanishedPins) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    const Guid constant = ToolNode(1);
    const Guid mask = ToolNode(2);
    const Guid sum = ToolNode(3);
    REQUIRE(bench.Add(0, constant, ConstantType) && bench.Add(0, mask, "Material.ComponentMask") &&
            bench.Add(0, sum, SumType) && bench.Retain(sum, "Gone", PinDirection::Input) &&
            bench.Retain(sum, "OldResult", PinDirection::Output) &&
            bench.Wire(0, constant, "Result", sum, "Gone") &&
            bench.Wire(0, sum, "OldResult", mask, "Input") && bench.Open());
    const Guid chosen[] = {constant, mask};
    REQUIRE(bench.Convert(chosen, MaterialNodeConversion::Parameter));
    REQUIRE(bench.converted.Size() == 2);
    CHECK(bench.HasWire(bench.converted[0].after, "Result", sum, "Gone"));
    CHECK(bench.HasWire(sum, "OldResult", bench.converted[1].after, "Input"));
    CHECK(bench.document.graphs[0].edges.Size() == 2);
    REQUIRE(bench.Find(sum) != nullptr);
    CHECK(bench.Find(sum)->retainedPins.Size() == 2);
}

// Texture Sample은 텍스처의 모양에 맞는 파라미터가 된다. 텍스처와 샘플러 종류가 남는다.
TEST(MaterialNodeConversion_FollowsTheTexture) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    NodeAssetsBench& assets = bench.nodes;
    REQUIRE(assets.MakeAsset<Texture2DArray>("T_Array", ArrayTextureId) &&
            assets.MakeAsset<TextureCubeArray>("T_CubeArray", CubeArrayTextureId) &&
            assets.MakeAsset<VolumeTexture>("T_Volume", VolumeTextureId));

    struct Expected {
        uint64 texture;
        StringView type;
    };

    const Expected expected[] = {
        {NormalTextureId, "Material.TextureSampleParameter2D"},
        {CubeTextureId, "Material.TextureSampleParameterCube"},
        {ArrayTextureId, "Material.TextureSampleParameter2DArray"},
        {CubeArrayTextureId, "Material.TextureSampleParameterCubeArray"},
        {VolumeTextureId, "Material.TextureSampleParameterVolume"},
    };
    Array<Guid> chosen(assets.env.allocator);
    for (const Expected& entry : expected) {
        const Guid node = ToolNode(1 + chosen.Size());
        REQUIRE(bench.AddFilled(node, SampleType, entry.texture) && chosen.TryPushBack(node));
    }

    REQUIRE(bench.Open());
    REQUIRE(bench.Convert(chosen.View(), MaterialNodeConversion::Parameter));
    REQUIRE(bench.converted.Size() == chosen.Size());
    for (usize index = 0; index < chosen.Size(); ++index) {
        const Guid after = bench.converted[index].after;
        CHECK(bench.TypeAfter(chosen[index]) == assets.Intern(expected[index].type));
        const auto seen = assets.Look(expected[index].type, TextureField, bench.Stored(after));
        CHECK(seen.asset == FixedId(expected[index].texture));
    }

    const auto normal =
        assets.Look(expected[0].type, TextureField, bench.Stored(bench.converted[0].after));
    CHECK(normal.sampler == static_cast<int64>(SamplerType::Normal));
}

// Texture Object로 바꾸면 없는 입력 핀의 연결은 끊기고, 맞지 않던 샘플러 종류는 고쳐진다.
TEST(MaterialNodeConversion_SampleToObject) {
    ConversionBench bench;
    REQUIRE(bench.ok);
    const Guid sample = ToolNode(1);
    const Guid coordinate = ToolNode(2);
    REQUIRE(bench.AddMismatched(sample, NormalTextureId) &&
            bench.Add(0, coordinate, "Material.Constant2") &&
            bench.Wire(0, coordinate, "Result", sample, "Coordinates"));
    REQUIRE(bench.Open());
    REQUIRE(bench.Convert(Span<const Guid>(&sample, 1), MaterialNodeConversion::TextureObject));
    CHECK(bench.document.graphs[0].edges.IsEmpty());
    const auto seen =
        bench.nodes.Look(ObjectType, TextureField, bench.Stored(bench.converted[0].after));
    CHECK(seen.asset == FixedId(NormalTextureId) &&
          seen.sampler == static_cast<int64>(SamplerType::Normal));
}

// 고른 텍스처는 그것을 받는 노드에만 들어가고, Sparse Volume Texture도 제 노드에 들어간다.
TEST(MaterialNodeAssets_UsesTheSelectedTexture) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok && bench.MakeAsset<StaticSparseVolumeTexture>("SVT_Smoke", SparseTextureId));
    constexpr StringView SparseType = "Material.SparseVolumeTextureObject";
    constexpr StringView CubeType = "Material.TextureSampleParameterCube";
    CHECK(!bench.assets->HasSelectedTexture());
    const AssetId function[] = {FixedId(FirstFunctionId)};
    bench.browser.chosen = function;
    CHECK(!bench.assets->HasSelectedTexture());

    const AssetId chosen[] = {FixedId(FirstFunctionId), FixedId(NormalTextureId),
                              FixedId(CubeTextureId), FixedId(SparseTextureId)};
    bench.browser.chosen = chosen;
    CHECK(bench.assets->HasSelectedTexture());
    const auto use = [&](StringView type, Array<uint8>& properties) noexcept {
        const Result<bool> used = bench.assets->UseSelectedTexture(bench.Intern(type), properties);
        CHECK(used);
        return used && used.Value();
    };
    Array<uint8> sample = bench.Record(SampleType);
    CHECK(use(SampleType, sample));
    CHECK(bench.Look(SampleType, TextureField, sample.View()).asset == FixedId(NormalTextureId));
    CHECK(bench.Look(SampleType, TextureField, sample.View()).sampler ==
          static_cast<int64>(SamplerType::Normal));
    Array<uint8> cube = bench.Record(CubeType);
    CHECK(use(CubeType, cube));
    CHECK(bench.Look(CubeType, TextureField, cube.View()).asset == FixedId(CubeTextureId));
    Array<uint8> sparse = bench.Record(SparseType);
    CHECK(use(SparseType, sparse));
    CHECK(bench.Look(SparseType, "sparseVolumeTexture", sparse.View()).asset ==
          FixedId(SparseTextureId));

    // 함수 호출은 텍스처를 받지 않는다.
    Array<uint8> call = bench.Record("Material.FunctionCall");
    CHECK(!use("Material.FunctionCall", call));
    CHECK(!bench.assets->TakesTexture(bench.Intern("Material.FunctionCall")));
    CHECK(bench.assets->TakesTexture(bench.Intern(SparseType)));
}

} // namespace material_node_conversion_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
