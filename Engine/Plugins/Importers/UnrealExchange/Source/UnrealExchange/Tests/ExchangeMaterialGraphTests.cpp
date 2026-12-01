#include "ExchangeMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Material/MaterialModule.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <MaterialSchema/MaterialPinValue.generated.h>
#include <MaterialSchema/MaterialPinValue.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>
#include <UnrealExchange/ExchangeMaterialSettings.h>

// 머티리얼 그래프 순수 변환 시험이다(Docs/Design/UnrealExchange 8.7절 14번 "UX4b1b 착수 세부" —
// UX4b1b1): golden M_Golden(노드·간선·출력·속성·결정적 id·layout), 엔진 LightFunction 머티리얼
// (domain 변환), M_GoldenSubstrate(FrontMaterial 연결 → 실패), 경로 편집으로 번역 못 한
// 노드(닿음 = 실패, 안 닿음 = 빠짐), 연결 mask(ComponentMask), Opacity 두 곳, 파라미터 맞춤(기본값
// 차이·id 충돌·종류 충돌), 상수 입력, 모르는 속성, 짝 없는 연결, 속성 집합 ShadingModel, Decal
// domain, 호출 계약.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_material_graph_tests_file {

namespace {

constexpr StringView GoldenMaterialPath = "/Game/RxGolden/M_Golden.M_Golden";
constexpr StringView SubstratePath = "/Game/RxGoldenSubstrate/M_GoldenSubstrate.M_GoldenSubstrate";
constexpr StringView LightFunctionPath =
    "/Engine/EngineMaterials/DefaultLightFunctionMaterial.DefaultLightFunctionMaterial";

// Material 타입·Name pool을 가진 Registry와 그 pool의 노드 등록부(쿠킹 MaterialCookCatalog와 같은
// 구성 — Material·Function domain schema와 엔진 노드)다.
struct GraphEnv {
    explicit GraphEnv(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          objects(allocator, types, ContextId{0x4d47ull, 1}, Options(names)),
          access(objects.OwnerAccess()), registry(allocator, names), nodes(allocator),
          schema(material::MaterialGraphKind::Material, nodes, names, allocator),
          functionSchema(material::MaterialGraphKind::Function, nodes, names, allocator) {
        ready = static_cast<bool>(RegisterMaterialTypes(modules)) && registry.Initialize() &&
                schema.Ready() && functionSchema.Ready() &&
                registry.RegisterSchema(schema, ModuleLease()) &&
                registry.RegisterSchema(functionSchema, ModuleLease()) &&
                nodes.RegisterGroups(registry, schema, material::BuiltinMaterialNodeGroups(),
                                     ModuleLease()) &&
                nodes.RegisterGroups(registry, functionSchema,
                                     material::BuiltinMaterialNodeGroups(), ModuleLease());
    }

    ~GraphEnv() {
        CHECK(objects.Shutdown(access));
        CHECK(names.Shutdown());
        CHECK(modules.Unregister());
        CHECK(types.Shutdown());
    }

    static RegistryOptions Options(NamePool& pool) noexcept {
        (void)pool.Initialize();
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    ObjectRegistry objects;
    ObjectAccessContext access;
    nodegraph::NodeTypeRegistry registry;
    material::MaterialNodeCatalog nodes;
    material::MaterialGraphSchema schema;
    material::MaterialGraphSchema functionSchema;
    bool ready = false;
};

bool OpenFixture(Allocator& allocator, StringView fixture, ExchangeBundle& bundle) noexcept {
    StringBuilder<512> directory(allocator);
    ExchangeDiagnostics diagnostics(allocator);
    return FixtureSourcePath(fixture, directory) &&
           ReadExchangeBundle(platform::PhysicalFileSystem(), directory.View(), {}, bundle,
                              diagnostics);
}

// 편집한 사본 하나의 설정·그래프 번역 결과다.
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : edited(allocator), usage(allocator), document(allocator), layout(allocator),
          warnings(allocator) {
    }

    EditedAsset edited;
    material::MaterialTraitsDesc traits;
    material::VertexInputUsage usage;
    MaterialPreviewSettings preview;
    nodegraph::GraphDocument document;
    nodegraph::GraphDocumentLayout layout;
    Array<ExchangeSettingWarning> warnings;
    ExchangeMaterialFailure failure;
    ErrorCode error = ErrorCode::None;
    bool prepared = false;
};

void Run(GraphEnv& env, Allocator& allocator, const ExchangeAsset& base, Span<const JsonEdit> edits,
         Attempt& attempt) noexcept {
    attempt.prepared = Edit(allocator, base, {}, edits, attempt.edited);
    if (!attempt.prepared) {
        return;
    }

    ExchangeMaterialSettingsInput settings;
    settings.asset = &attempt.edited.asset;
    settings.registry = &env.objects;
    settings.access = env.access;
    Array<ExchangeSettingWarning> settingWarnings(allocator);
    ExchangeMaterialFailure settingFailure;
    REQUIRE(TranslateExchangeMaterialSettings(settings, attempt.traits, attempt.usage,
                                              attempt.preview, settingWarnings, settingFailure));
    ExchangeMaterialGraphInput input;
    input.asset = &attempt.edited.asset;
    input.traits = &attempt.traits;
    input.nodeTypes = &env.registry;
    input.catalog = &env.nodes;
    input.registry = &env.objects;
    input.access = env.access;
    input.allocator = &allocator;
    auto translated = TranslateExchangeMaterialGraph(input, attempt.document, attempt.layout,
                                                     attempt.warnings, attempt.failure);
    attempt.error = translated ? ErrorCode::None : translated.Error();
}

const nodegraph::Graph& Main(const Attempt& attempt) noexcept {
    return attempt.document.graphs[0];
}

// type 노드 수다.
usize CountType(GraphEnv& env, const Attempt& attempt, StringView type) noexcept {
    auto name = env.names.TryFind(type);
    usize count = 0;
    for (const nodegraph::GraphNode& node : Main(attempt).nodes) {
        count += name && node.type == name.Value() ? 1 : 0;
    }

    return count;
}

const nodegraph::GraphNode* FindType(GraphEnv& env, const Attempt& attempt, StringView type,
                                     usize skip = 0) noexcept {
    auto name = env.names.TryFind(type);
    for (const nodegraph::GraphNode& node : Main(attempt).nodes) {
        if (name && node.type == name.Value()) {
            if (skip == 0) {
                return &node;
            }

            --skip;
        }
    }

    return nullptr;
}

// from 노드의 fromPin → to 노드의 toPin 간선이 있는가.
bool HasEdge(GraphEnv& env, const Attempt& attempt, const nodegraph::GraphNode* from,
             StringView fromPin, const nodegraph::GraphNode* to, StringView toPin) noexcept {
    auto fromName = env.names.TryFind(fromPin);
    auto toName = env.names.TryFind(toPin);
    if (from == nullptr || to == nullptr || !fromName || !toName) {
        return false;
    }

    for (const nodegraph::GraphEdge& edge : Main(attempt).edges) {
        if (edge.fromNode == from->id && edge.fromPin == fromName.Value() &&
            edge.toNode == to->id && edge.toPin == toName.Value()) {
            return true;
        }
    }

    return false;
}

usize CountWarnings(const Attempt& attempt, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const ExchangeSettingWarning& warning : attempt.warnings) {
        count += warning.code == code ? 1 : 0;
    }

    return count;
}

bool LoadScalar(GraphEnv& env, Allocator& allocator, const nodegraph::GraphNode& node,
                material::ScalarParameterProperties& out) noexcept {
    auto lease = env.types.AcquireValueType(
        GeneratedType<material::ScalarParameterProperties>::Id(), TypeKind::Struct);
    return lease && LoadStructRecord(allocator, env.objects, env.access,
                                     node.properties.bytes.View(), lease.Value(), &out);
}

// 설정 표의 ShadingModel 행 번호다.
uint64 ShadingRow() noexcept {
    const Span<const ExchangeSettingRow> rows = ExchangeMaterialSettingRows();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].ueKey == "ShadingModel") {
            return index;
        }
    }

    return rows.Size();
}

bool Rejected(const Attempt& attempt, AssetDiagnosticCode code, ErrorCode error,
              uint64 detail) noexcept {
    return attempt.prepared && attempt.error == error && attempt.failure.code == code &&
           attempt.failure.detail == detail;
}

// 파라미터 노드 하나의 JSON이다(이름·기본값·GUID A 칸).
constexpr StringView TwoScalars =
    R"([{"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName":)"
    R"( "Rough", "DefaultValue": 0.2, "ExpressionGUID": {"A": 1, "B": 2, "C": 3, "D": 4}}},)"
    R"( {"name": "S1", "class": "MaterialExpressionScalarParameter", "position": [0, 100],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName":)"
    R"( "rough", "DefaultValue": 0.7, "ExpressionGUID": {"A": 5, "B": 6, "C": 7, "D": 8}}}])";
constexpr StringView TwoOutputs =
    R"([{"name": "Roughness", "from": {"node": "S0", "output": 0}, "mask": null, "constant": null},)"
    R"( {"name": "Metallic", "from": {"node": "S1", "output": 0}, "mask": null, "constant": null}])";

// TwoScalars에서 둘째 이름이 다르고 GUID가 같다(id 충돌).
constexpr StringView CollidingScalars =
    R"([{"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName":)"
    R"( "Rough", "DefaultValue": 0.2, "ExpressionGUID": {"A": 1, "B": 2, "C": 3, "D": 4}}},)"
    R"( {"name": "S1", "class": "MaterialExpressionScalarParameter", "position": [0, 100],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName":)"
    R"( "Other", "DefaultValue": 0.7, "ExpressionGUID": {"A": 1, "B": 2, "C": 3, "D": 4}}}])";
// 같은 이름의 Scalar와 Vector 파라미터다(종류 충돌).
constexpr StringView MixedKinds =
    R"([{"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName":)"
    R"( "Rough", "DefaultValue": 0.2, "ExpressionGUID": {"A": 1, "B": 2, "C": 3, "D": 4}}},)"
    R"( {"name": "S1", "class": "MaterialExpressionVectorParameter", "position": [0, 100],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": [1, 1, 1, 0]}, {"name": "", "mask":)"
    R"( [1, 0, 0, 0]}, {"name": "", "mask": [0, 1, 0, 0]}, {"name": "", "mask": [0, 0, 1, 0]},)"
    R"( {"name": "", "mask": [0, 0, 0, 1]}, {"name": "", "mask": [1, 1, 1, 1]}], "properties":)"
    R"( {"ParameterName": "rough", "DefaultValue": {"R": 1, "G": 1, "B": 1, "A": 1},)"
    R"( "ExpressionGUID": {"A": 5, "B": 6, "C": 7, "D": 8}}}])";

} // namespace

// golden M_Golden: Constant3Vector → BaseColor, ScalarParameter → Roughness. 노드 넷(상수·파라미터·
// 출력·표면), 간선 셋, 파라미터 속성(이름·기본값·ExpressionGUID → parameterId), layout, 같은 입력은
// 같은 결과(결정적 id).
TEST(UnrealExchange_MaterialGraphGolden) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const uint32 golden = FindAsset(bundle, GoldenMaterialPath);
        REQUIRE(golden < bundle.Assets().Size());
        Attempt first(allocator);
        Run(env, allocator, bundle.Assets()[golden], {}, first);
        REQUIRE(first.error == ErrorCode::None);
        CHECK(first.warnings.IsEmpty());
        REQUIRE(first.document.graphs.Size() == 1 && first.layout.graphs.Size() == 1);
        CHECK(Main(first).nodes.Size() == 4 && Main(first).edges.Size() == 3);
        const nodegraph::GraphNode* constant = FindType(env, first, "Material.Constant3");
        const nodegraph::GraphNode* scalar = FindType(env, first, "Material.ScalarParameter");
        const nodegraph::GraphNode* surface =
            FindType(env, first, "Material.SurfaceFromShadingModel");
        const nodegraph::GraphNode* output = FindType(env, first, "Material.Output");
        CHECK(HasEdge(env, first, constant, "Result", surface, "BaseColor"));
        CHECK(HasEdge(env, first, scalar, "Result", surface, "Roughness"));
        CHECK(HasEdge(env, first, surface, "Result", output, "Surface"));
        REQUIRE(scalar != nullptr);
        material::ScalarParameterProperties properties;
        REQUIRE(LoadScalar(env, allocator, *scalar, properties));
        auto roughness = env.names.TryFind("Roughness");
        CHECK(roughness && properties.parameterName == roughness.Value());
        CHECK(properties.defaultValue > 0.59f && properties.defaultValue < 0.61f);
        // ExpressionGUID {771328588, 1203031128, -685321836, 613332944}.
        const Guid expected{(uint64{771328588} << 32) | 1203031128u,
                            (uint64{static_cast<uint32>(-685321836)} << 32) | 613332944u};
        CHECK(properties.parameterId == expected);
        CHECK(first.layout.graphs[0].nodes.Size() == 4);

        Attempt second(allocator);
        Run(env, allocator, bundle.Assets()[golden], {}, second);
        REQUIRE(second.error == ErrorCode::None);
        REQUIRE(Main(second).nodes.Size() == Main(first).nodes.Size());
        for (usize index = 0; index < Main(first).nodes.Size(); ++index) {
            const Span<const uint8> left = Main(first).nodes[index].properties.bytes.View();
            const Span<const uint8> right = Main(second).nodes[index].properties.bytes.View();
            CHECK(Main(first).nodes[index].id == Main(second).nodes[index].id &&
                  left.Size() == right.Size() &&
                  platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
        }

        CHECK(first.document.mainGraph == second.document.mainGraph);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 엔진 LightFunction 머티리얼: 표면 노드 없이 EmissiveColor → SurfaceLightFunction.Color → 출력.
// M_GoldenSubstrate: FrontMaterial이 연결되어 UX5b 전이라 실패.
TEST(UnrealExchange_MaterialGraphDomainsAndSubstrate) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle baked(allocator);
        REQUIRE(OpenFixture(allocator, "GoldenBaked.rxbundle", baked));
        const uint32 light = FindAsset(baked, LightFunctionPath);
        REQUIRE(light < baked.Assets().Size());
        Attempt lightFunction(allocator);
        Run(env, allocator, baked.Assets()[light], {}, lightFunction);
        REQUIRE(lightFunction.error == ErrorCode::None);
        CHECK(CountType(env, lightFunction, "Material.SurfaceFromShadingModel") == 0);
        const nodegraph::GraphNode* domain =
            FindType(env, lightFunction, "Material.SurfaceLightFunction");
        CHECK(HasEdge(env, lightFunction, FindType(env, lightFunction, "Material.Constant"),
                      "Result", domain, "Color"));
        CHECK(HasEdge(env, lightFunction, domain, "Result",
                      FindType(env, lightFunction, "Material.Output"), "Surface"));

        ExchangeBundle substrate(allocator);
        REQUIRE(OpenFixture(allocator, "GoldenSubstrate.rxbundle", substrate));
        const uint32 slab = FindAsset(substrate, SubstratePath);
        REQUIRE(slab < substrate.Assets().Size());
        Attempt front(allocator);
        Run(env, allocator, substrate.Assets()[slab], {}, front);
        CHECK(Rejected(front, AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported,
                       ExchangeMaterialGraphOutputDetail));

        // Decal domain: 표면 결과 → SurfaceToDecal.DecalMaterial → 출력.
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const uint32 golden = FindAsset(bundle, GoldenMaterialPath);
        const JsonEdit decalEdit[] = {{"settings.MaterialDomain", R"("MD_DeferredDecal")"}};
        Attempt decal(allocator);
        Run(env, allocator, bundle.Assets()[golden], decalEdit, decal);
        REQUIRE(decal.error == ErrorCode::None);
        const nodegraph::GraphNode* toDecal = FindType(env, decal, "Material.SurfaceToDecal");
        CHECK(HasEdge(env, decal, FindType(env, decal, "Material.SurfaceFromShadingModel"),
                      "Result", toDecal, "DecalMaterial"));
        CHECK(HasEdge(env, decal, toDecal, "Result", FindType(env, decal, "Material.Output"),
                      "Surface"));

        // 속성 집합 + DefaultLit 아닌 ShadingModel은 UXR18 전이라 실패.
        const JsonEdit attributes[] = {{"settings.bUseMaterialAttributes", "true"},
                                       {"settings.ShadingModel", R"("MSM_Unlit")"}};
        Attempt unlit(allocator);
        Run(env, allocator, bundle.Assets()[golden], attributes, unlit);
        CHECK(Rejected(unlit, AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported,
                       ShadingRow()));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 번역 못 한 노드: 닿으면 실패(detail = 닿은 수), 닿지 않으면 빼고 경고. 연결 mask가 출력 mask와
// 다르면 ComponentMask, Opacity는 출력과 표면 두 곳, 모르는 속성은 경고, 짝 없는 연결은 형식 위반.
TEST(UnrealExchange_MaterialGraphEdits) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];

        const JsonEdit bogus[] = {{"data.nodes.0.class", R"("MaterialExpressionBogus")"}};
        Attempt reached(allocator);
        Run(env, allocator, golden, bogus, reached);
        CHECK(Rejected(reached, AssetDiagnosticCode::UntranslatedMaterialNode,
                       ErrorCode::Unsupported, 1));

        const JsonEdit unreachedEdit[] = {{"data.nodes.0.class", R"("MaterialExpressionBogus")"},
                                          {"data.outputs.0.from", "null"}};
        Attempt unreached(allocator);
        Run(env, allocator, golden, unreachedEdit, unreached);
        REQUIRE(unreached.error == ErrorCode::None);
        CHECK(CountWarnings(unreached, AssetDiagnosticCode::UntranslatedMaterialNode) == 1);
        CHECK(Main(unreached).nodes.Size() == 3);

        const JsonEdit maskEdit[] = {{"data.outputs.0.mask", "[1, 0, 0, 0]"}};
        Attempt masked(allocator);
        Run(env, allocator, golden, maskEdit, masked);
        REQUIRE(masked.error == ErrorCode::None);
        const nodegraph::GraphNode* mask = FindType(env, masked, "Material.ComponentMask");
        CHECK(HasEdge(env, masked, FindType(env, masked, "Material.Constant3"), "Result", mask,
                      "Input"));
        CHECK(HasEdge(env, masked, mask, "Result",
                      FindType(env, masked, "Material.SurfaceFromShadingModel"), "BaseColor"));

        const JsonEdit opacityEdit[] = {
            {"data.outputs.8.from",
             R"({"node": "MaterialExpressionScalarParameter_0", "output": 0})"}};
        Attempt opacity(allocator);
        Run(env, allocator, golden, opacityEdit, opacity);
        REQUIRE(opacity.error == ErrorCode::None);
        const nodegraph::GraphNode* scalar = FindType(env, opacity, "Material.ScalarParameter");
        CHECK(HasEdge(env, opacity, scalar, "Result", FindType(env, opacity, "Material.Output"),
                      "Opacity"));
        CHECK(HasEdge(env, opacity, scalar, "Result",
                      FindType(env, opacity, "Material.SurfaceFromShadingModel"), "Opacity"));

        const JsonEdit unknownEdit[] = {{"data.nodes.1.properties.Bogus", "1"}};
        Attempt unknown(allocator);
        Run(env, allocator, golden, unknownEdit, unknown);
        REQUIRE(unknown.error == ErrorCode::None);
        CHECK(CountWarnings(unknown, AssetDiagnosticCode::UnsupportedSetting) == 1 &&
              unknown.warnings[0].detail == 1 && unknown.warnings[0].key == "Bogus");

        // Multiply(A ← 파라미터, B는 상수 칸 ConstB 2) → Roughness.
        constexpr StringView Multiply =
            R"([{"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
            R"("ParameterName": "P", "DefaultValue": 1, "ExpressionGUID": {"A": 1, "B": 0, "C": 0, "D": 0}}},)"
            R"( {"name": "M0", "class": "MaterialExpressionMultiply", "position": [100, 0],)"
            R"( "inputs": [{"name": "A", "from": {"node": "S0", "output": 0}, "mask": null},)"
            R"( {"name": "B", "from": null, "mask": null}], "outputs": [{"name": "", "mask": null}],)"
            R"( "properties": {"ConstA": 0, "ConstB": 2}}])";
        const JsonEdit multiplyEdit[] = {{"data.nodes", Multiply},
                                         {"data.outputs.0.from", "null"},
                                         {"data.outputs.3.from", R"({"node": "M0", "output": 0})"}};
        Attempt multiply(allocator);
        Run(env, allocator, golden, multiplyEdit, multiply);
        REQUIRE(multiply.error == ErrorCode::None);
        const nodegraph::GraphNode* product = FindType(env, multiply, "Material.Multiply");
        REQUIRE(product != nullptr && product->inputDefaults.Size() == 1);
        auto bPin = env.names.TryFind("B");
        CHECK(bPin && product->inputDefaults[0].pin == bPin.Value());

        constexpr StringView Unmatched =
            R"([{"name": "M0", "class": "MaterialExpressionMultiply", "position": [0, 0],)"
            R"( "inputs": [{"name": "Nope", "from": {"node": "M1", "output": 0}, "mask": null}],)"
            R"( "outputs": [{"name": "", "mask": null}], "properties": {}},)"
            R"( {"name": "M1", "class": "MaterialExpressionMultiply", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {}}])";
        const JsonEdit unmatchedEdit[] = {{"data.nodes", Unmatched},
                                          {"data.outputs.0.from", R"({"node": "M0", "output": 0})"},
                                          {"data.outputs.3.from", "null"}};
        Attempt unmatched(allocator);
        Run(env, allocator, golden, unmatchedEdit, unmatched);
        CHECK(Rejected(unmatched, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, 0));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파라미터 맞춤: 같은 이름(대소문자 무시)·같은 종류는 둘 다 남고 둘째가 첫 노드의 parameterId·
// 기본값을 받는다(기본값 차이 경고). 다른 이름의 같은 GUID는 둘째를 고정 유도로 바꾼다. 같은
// 이름·다른 종류는 실패.
TEST(UnrealExchange_MaterialGraphParameters) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        const JsonEdit sameEdit[] = {{"data.nodes", TwoScalars}, {"data.outputs", TwoOutputs}};
        Attempt same(allocator);
        Run(env, allocator, golden, sameEdit, same);
        REQUIRE(same.error == ErrorCode::None);
        REQUIRE(CountType(env, same, "Material.ScalarParameter") == 2);
        CHECK(CountWarnings(same, AssetDiagnosticCode::ParameterDefaultConflict) == 1);
        material::ScalarParameterProperties a;
        material::ScalarParameterProperties b;
        REQUIRE(LoadScalar(env, allocator, *FindType(env, same, "Material.ScalarParameter"), a));
        REQUIRE(LoadScalar(env, allocator, *FindType(env, same, "Material.ScalarParameter", 1), b));
        CHECK(a.parameterId == b.parameterId && a.defaultValue == b.defaultValue &&
              a.defaultValue > 0.19f && a.defaultValue < 0.21f);

        const JsonEdit collideEdit[] = {{"data.nodes", CollidingScalars},
                                        {"data.outputs", TwoOutputs}};
        Attempt collide(allocator);
        Run(env, allocator, golden, collideEdit, collide);
        REQUIRE(collide.error == ErrorCode::None);
        CHECK(CountWarnings(collide, AssetDiagnosticCode::ParameterIdCollision) == 1);
        REQUIRE(LoadScalar(env, allocator, *FindType(env, collide, "Material.ScalarParameter"), a));
        REQUIRE(
            LoadScalar(env, allocator, *FindType(env, collide, "Material.ScalarParameter", 1), b));
        CHECK(a.parameterId != b.parameterId);

        const JsonEdit kindEdit[] = {{"data.nodes", MixedKinds}, {"data.outputs", TwoOutputs}};
        Attempt kind(allocator);
        Run(env, allocator, golden, kindEdit, kind);
        CHECK(
            Rejected(kind, AssetDiagnosticCode::ParameterKindConflict, ErrorCode::Unsupported, 1));

        // 호출 계약: 등록부 없음.
        ExchangeMaterialGraphInput empty;
        nodegraph::GraphDocument document(allocator);
        nodegraph::GraphDocumentLayout layout(allocator);
        Array<ExchangeSettingWarning> warnings(allocator);
        ExchangeMaterialFailure failure;
        auto contract = TranslateExchangeMaterialGraph(empty, document, layout, warnings, failure);
        CHECK(!contract && contract.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSource);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

const nodegraph::GraphNode* NodeWithInputDefault(GraphEnv& env, const Attempt& attempt,
                                                 StringView type, StringView pin) noexcept {
    const nodegraph::GraphNode* node = FindType(env, attempt, type);
    auto name = env.names.TryFind(pin);
    if (node == nullptr || !name) {
        return nullptr;
    }

    for (const nodegraph::PinValueEntry& entry : node->inputDefaults) {
        if (entry.pin == name.Value()) {
            return node;
        }
    }

    return nullptr;
}

} // namespace

// 출력 칸: 두 곳(Opacity)에 가는 mask 연결은 ComponentMask 하나, 색 상수 `{R,G,B,A}`는 Constant3,
// 상수는 연결보다 우선이고 WorldPositionOffset 상수는 쓰지 않는다. ShadingModel 핀은 설정이
// FromMaterialExpression일 때만 잇는다. PostProcess·Volume domain 변환.
TEST(UnrealExchange_MaterialGraphOutputs) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        constexpr StringView FromConstant3 =
            R"({"node": "MaterialExpressionConstant3Vector_0", "output": 0})";
        constexpr StringView FromScalar =
            R"({"node": "MaterialExpressionScalarParameter_0", "output": 0})";

        const JsonEdit opacityMask[] = {{"data.outputs.8.from", FromConstant3},
                                        {"data.outputs.8.mask", "[1, 0, 0, 0]"}};
        Attempt opacity(allocator);
        Run(env, allocator, golden, opacityMask, opacity);
        REQUIRE(opacity.error == ErrorCode::None);
        const nodegraph::GraphNode* mask = FindType(env, opacity, "Material.ComponentMask");
        CHECK(CountType(env, opacity, "Material.ComponentMask") == 1);
        CHECK(HasEdge(env, opacity, mask, "Result", FindType(env, opacity, "Material.Output"),
                      "Opacity"));
        CHECK(HasEdge(env, opacity, mask, "Result",
                      FindType(env, opacity, "Material.SurfaceFromShadingModel"), "Opacity"));

        const JsonEdit constants[] = {
            {"data.outputs.0.from", "null"},
            {"data.outputs.0.constant", R"({"R": 0.1, "G": 0.2, "B": 0.3, "A": 1})"},
            {"data.outputs.3.constant", "0.25"},
            {"data.outputs.10.constant", "1"}};
        Attempt constant(allocator);
        Run(env, allocator, golden, constants, constant);
        REQUIRE(constant.error == ErrorCode::None);
        const nodegraph::GraphNode* surface =
            FindType(env, constant, "Material.SurfaceFromShadingModel");
        CHECK(CountType(env, constant, "Material.Constant3") == 2);
        CHECK(HasEdge(env, constant, FindType(env, constant, "Material.Constant"), "Result",
                      surface, "Roughness"));
        CHECK(!HasEdge(env, constant, FindType(env, constant, "Material.ScalarParameter"), "Result",
                       surface, "Roughness"));
        CHECK(CountType(env, constant, "Material.Constant") == 1 && constant.warnings.IsEmpty());

        const JsonEdit unlitPin[] = {{"settings.ShadingModel", R"("MSM_Unlit")"},
                                     {"data.outputs.26.from", FromScalar}};
        Attempt unlit(allocator);
        Run(env, allocator, golden, unlitPin, unlit);
        REQUIRE(unlit.error == ErrorCode::None);
        CHECK(!HasEdge(env, unlit, FindType(env, unlit, "Material.ScalarParameter"), "Result",
                       FindType(env, unlit, "Material.SurfaceFromShadingModel"), "ShadingModel"));
        const JsonEdit expressionPin[] = {
            {"settings.ShadingModel", R"("MSM_FromMaterialExpression")"},
            {"data.outputs.26.from", FromScalar}};
        Attempt expression(allocator);
        Run(env, allocator, golden, expressionPin, expression);
        REQUIRE(expression.error == ErrorCode::None);
        CHECK(HasEdge(env, expression, FindType(env, expression, "Material.ScalarParameter"),
                      "Result", FindType(env, expression, "Material.SurfaceFromShadingModel"),
                      "ShadingModel"));

        const JsonEdit postEdit[] = {{"settings.MaterialDomain", R"("MD_PostProcess")"},
                                     {"data.outputs.7.from", FromConstant3}};
        Attempt post(allocator);
        Run(env, allocator, golden, postEdit, post);
        REQUIRE(post.error == ErrorCode::None);
        CHECK(CountType(env, post, "Material.SurfaceFromShadingModel") == 0);
        CHECK(HasEdge(env, post, FindType(env, post, "Material.Constant3"), "Result",
                      FindType(env, post, "Material.SurfacePostProcess"), "Color"));

        const JsonEdit volumeEdit[] = {{"settings.MaterialDomain", R"("MD_Volume")"}};
        Attempt volume(allocator);
        Run(env, allocator, golden, volumeEdit, volume);
        REQUIRE(volume.error == ErrorCode::None);
        CHECK(HasEdge(env, volume, FindType(env, volume, "Material.Constant3"), "Result",
                      FindType(env, volume, "Material.SurfaceVolumetricFogCloud"), "Albedo"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 번역 판정과 도달: 이 단계 제외 클래스(함수 호출)·TODO 상태 노드가 닿으면 실패, 쓰지 않는
// PinBase는 뿌리가 아니라 빠진다, custom output(출력 없는 노드)과 이름 있는 reroute 선언을 거친
// 번역 못 한 노드도 닿음이다.
TEST(UnrealExchange_MaterialGraphReach) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];

        for (StringView reachedClass :
             {StringView(R"("MaterialExpressionMaterialFunctionCall")"),
              StringView(R"("MaterialExpressionRuntimeVirtualTextureSample")")}) {
            const JsonEdit edit[] = {{"data.nodes.0.class", reachedClass}};
            Attempt attempt(allocator);
            Run(env, allocator, golden, edit, attempt);
            CHECK(Rejected(attempt, AssetDiagnosticCode::UntranslatedMaterialNode,
                           ErrorCode::Unsupported, 1));
        }

        const JsonEdit pinBase[] = {
            {"data.nodes.+",
             R"({"name": "Pin0", "class": "MaterialExpressionPinBase", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [], "properties": {"PinDirection": "EGPD_Input"}})"}};
        Attempt unused(allocator);
        Run(env, allocator, golden, pinBase, unused);
        REQUIRE(unused.error == ErrorCode::None);
        CHECK(CountWarnings(unused, AssetDiagnosticCode::UntranslatedMaterialNode) == 1);

        const JsonEdit customOutput[] = {
            {"data.nodes.+",
             R"({"name": "Out0", "class": "MaterialExpressionBogusOutput", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [], "properties": {}})"}};
        Attempt custom(allocator);
        Run(env, allocator, golden, customOutput, custom);
        CHECK(Rejected(custom, AssetDiagnosticCode::UntranslatedMaterialNode,
                       ErrorCode::Unsupported, 1));

        constexpr StringView Reroute =
            R"([{"name": "B0", "class": "MaterialExpressionBogus", "position": [0, 0], "inputs": [],)"
            R"( "outputs": [{"name": "", "mask": null}], "properties": {}},)"
            R"( {"name": "D0", "class": "MaterialExpressionNamedRerouteDeclaration", "position":)"
            R"( [0, 0], "inputs": [{"name": "Input", "from": {"node": "B0", "output": 0}, "mask":)"
            R"( null}], "outputs": [{"name": "", "mask": null}], "properties": {"Name": "R"}},)"
            R"( {"name": "U0", "class": "MaterialExpressionNamedRerouteUsage", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties":)"
            R"( {"Declaration": {"subobject": "M_Golden:D0"}}}])";
        const JsonEdit rerouteEdit[] = {{"data.nodes", Reroute},
                                        {"data.outputs.0.from", "null"},
                                        {"data.outputs.3.from", R"({"node": "U0", "output": 0})"}};
        Attempt named(allocator);
        Run(env, allocator, golden, rerouteEdit, named);
        CHECK(Rejected(named, AssetDiagnosticCode::UntranslatedMaterialNode, ErrorCode::Unsupported,
                       1));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 핀 맞추기와 상수 입력: 표시 이름(StaticSwitch True·False), 별칭(Reroute Input → In), 노드 입력의
// 연결 mask(전체 출력에서 ComponentMask), Panner SpeedX·SpeedY → Speed 두 성분, 입력 있는 스위치
// 파라미터 둘은 둘 다 남고 각자의 입력을 잇는다.
TEST(UnrealExchange_MaterialGraphPins) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];

        constexpr StringView Switches =
            R"([{"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
            R"("ParameterName": "A", "DefaultValue": 0.1, "ExpressionGUID": {"A": 1, "B": 0, "C": 0, "D": 0}}},)"
            R"( {"name": "S1", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
            R"("ParameterName": "B", "DefaultValue": 0.9, "ExpressionGUID": {"A": 2, "B": 0, "C": 0, "D": 0}}},)"
            R"( {"name": "W0", "class": "MaterialExpressionStaticSwitchParameter", "position": [0, 0],)"
            R"( "inputs": [{"name": "True", "from": {"node": "S0", "output": 0}, "mask": null},)"
            R"( {"name": "False", "from": {"node": "S1", "output": 0}, "mask": null}],)"
            R"( "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName": "UseX",)"
            R"( "DefaultValue": true, "ExpressionGUID": {"A": 3, "B": 0, "C": 0, "D": 0}}},)"
            R"( {"name": "W1", "class": "MaterialExpressionStaticSwitchParameter", "position": [0, 0],)"
            R"( "inputs": [{"name": "True", "from": {"node": "S1", "output": 0}, "mask": null},)"
            R"( {"name": "False", "from": {"node": "S0", "output": 0}, "mask": null}],)"
            R"( "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName": "UseX",)"
            R"( "DefaultValue": true, "ExpressionGUID": {"A": 4, "B": 0, "C": 0, "D": 0}}}])";
        const JsonEdit switchEdit[] = {{"data.nodes", Switches},
                                       {"data.outputs.0.from", "null"},
                                       {"data.outputs.3.from", R"({"node": "W0", "output": 0})"},
                                       {"data.outputs.1.from", R"({"node": "W1", "output": 0})"}};
        Attempt switches(allocator);
        Run(env, allocator, golden, switchEdit, switches);
        REQUIRE(switches.error == ErrorCode::None);
        CHECK(CountType(env, switches, "Material.StaticSwitchParameter") == 2);
        const nodegraph::GraphNode* s0 = FindType(env, switches, "Material.ScalarParameter");
        const nodegraph::GraphNode* s1 = FindType(env, switches, "Material.ScalarParameter", 1);
        const nodegraph::GraphNode* w0 = FindType(env, switches, "Material.StaticSwitchParameter");
        const nodegraph::GraphNode* w1 =
            FindType(env, switches, "Material.StaticSwitchParameter", 1);
        CHECK((HasEdge(env, switches, s0, "Result", w0, "A") &&
               HasEdge(env, switches, s1, "Result", w1, "A")) ||
              (HasEdge(env, switches, s0, "Result", w1, "A") &&
               HasEdge(env, switches, s1, "Result", w0, "A")));

        const JsonEdit rerouteEdit[] = {
            {"data.nodes.+",
             R"({"name": "R0", "class": "MaterialExpressionReroute", "position": [0, 0],)"
             R"( "inputs": [{"name": "Input", "from": {"node": "MaterialExpressionScalarParameter_0",)"
             R"( "output": 0}, "mask": null}], "outputs": [{"name": "", "mask": null}],)"
             R"( "properties": {}})"},
            {"data.outputs.3.from", R"({"node": "R0", "output": 0})"}};
        Attempt reroute(allocator);
        Run(env, allocator, golden, rerouteEdit, reroute);
        REQUIRE(reroute.error == ErrorCode::None);
        CHECK(HasEdge(env, reroute, FindType(env, reroute, "Material.ScalarParameter"), "Result",
                      FindType(env, reroute, "Graph.Reroute"), "In"));

        const JsonEdit inputMask[] = {
            {"data.nodes.+",
             R"({"name": "M0", "class": "MaterialExpressionMultiply", "position": [0, 0],)"
             R"( "inputs": [{"name": "A", "from": {"node": "MaterialExpressionConstant3Vector_0",)"
             R"( "output": 1}, "mask": [1, 1, 0, 0]}, {"name": "B", "from": null, "mask": null}],)"
             R"( "outputs": [{"name": "", "mask": null}], "properties": {}})"},
            {"data.outputs.3.from", R"({"node": "M0", "output": 0})"}};
        Attempt masked(allocator);
        Run(env, allocator, golden, inputMask, masked);
        REQUIRE(masked.error == ErrorCode::None);
        const nodegraph::GraphNode* mask = FindType(env, masked, "Material.ComponentMask");
        CHECK(HasEdge(env, masked, FindType(env, masked, "Material.Constant3"), "Result", mask,
                      "Input"));
        CHECK(
            HasEdge(env, masked, mask, "Result", FindType(env, masked, "Material.Multiply"), "A"));

        const JsonEdit pannerEdit[] = {
            {"data.nodes.+",
             R"({"name": "P0", "class": "MaterialExpressionPanner", "position": [0, 0],)"
             R"( "inputs": [{"name": "Coordinate", "from": null, "mask": null}, {"name": "Time",)"
             R"( "from": null, "mask": null}, {"name": "Speed", "from": null, "mask": null}],)"
             R"( "outputs": [{"name": "", "mask": null}], "properties": {"SpeedX": 0.5,)"
             R"( "SpeedY": 0.25, "ConstCoordinate": 0}})"}};
        Attempt panner(allocator);
        Run(env, allocator, golden, pannerEdit, panner);
        REQUIRE(panner.error == ErrorCode::None);
        const nodegraph::GraphNode* pan =
            NodeWithInputDefault(env, panner, "Material.Panner", "Speed");
        REQUIRE(pan != nullptr);
        auto lease = env.types.AcquireValueType(GeneratedType<material::MaterialPinValue>::Id(),
                                                TypeKind::Struct);
        REQUIRE(lease);
        material::MaterialPinValue speed;
        REQUIRE(LoadStructRecord(allocator, env.objects, env.access,
                                 pan->inputDefaults[0].value.bytes.View(), lease.Value(), &speed));
        CHECK(speed.componentCount == 2 && speed.x == 0.5f && speed.y == 0.25f);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_material_graph_tests_file
