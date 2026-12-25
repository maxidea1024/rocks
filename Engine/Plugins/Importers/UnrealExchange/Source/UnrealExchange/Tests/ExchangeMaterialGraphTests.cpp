#include "ExchangeMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialModule.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <MaterialSchema/MaterialPinValue.generated.h>
#include <MaterialSchema/MaterialPinValue.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>
#include <UnrealExchange/ExchangeMaterialSettings.h>
#include <stdio.h>

// 머티리얼 그래프 순수 변환 시험이다(Docs/Design/UnrealExchange 8.7절 14번 "UX4b1b 착수 세부" —
// UX4b1b1): golden M_Golden(노드·간선·출력·속성·결정적 id·layout), 엔진 LightFunction 머티리얼
// (고전 핀), M_GoldenSubstrate(FrontMaterial 연결 → 실패), 경로 편집으로 번역 못 한
// 노드(닿음 = 실패, 안 닿음 = 빠짐), 연결 mask(ComponentMask), 출력 칸과 상수(UX11), 파라미터
// 맞춤(기본값 차이·id 충돌·종류 충돌), 상수 입력, 모르는 속성, 짝 없는 연결, 속성 집합
// ShadingModel, Decal domain, 호출 계약, 하위 그래프(UX4b1b4a — Composite 접기·중첩·통과·구조
// 오류), 함수·컬렉션 (UX4b1b3a — 함수 그래프, 함수 호출·컬렉션 노드, 덤프 모양 오류, 컬렉션 상한).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_material_graph_tests_file {

namespace {

constexpr StringView GoldenMaterialPath = "/Game/RxGolden/M_Golden.M_Golden";
constexpr StringView SubstratePath = "/Game/RxGoldenSubstrate/M_GoldenSubstrate.M_GoldenSubstrate";
constexpr StringView SubstrateAttributesPath =
    "/Game/RxGoldenSubstrate/M_GoldenSubstrateAttributes.M_GoldenSubstrateAttributes";
constexpr StringView SubstrateClassicPath = "/Game/RxGoldenSubstrate/M_Golden.M_Golden";
// 내장 속성 FrontMaterial(Guid 5973A03E-13A7-4E08-92D0-CEDDF2936CF8)의 SetAttributes 입력 key다.
constexpr StringView FrontAttributePin = "A_5973a03e13a74e0892d0ceddf2936cf8";
// 함수·컬렉션 묶음(Functions.rxbundle — 엔진 BreakOutFloat2Components·MPC_R2T 사본과 둘을 쓰는
// 머티리얼)이다.
constexpr StringView FunctionPath = "/Game/RxFunctions/MF_BreakOut.MF_BreakOut";
constexpr StringView CollectionPath = "/Game/RxFunctions/MPC_Golden.MPC_Golden";
constexpr StringView FunctionUserPath = "/Game/RxFunctions/M_FunctionUser.M_FunctionUser";
// 함수 입력 Float2의 호출 핀 key(P_ + UE Id)다.
constexpr StringView CallInputPin = "P_0fc5c56b4335798f20cb928cf1c87421";
constexpr StringView CallOutputPin = "P_6bc893c247fcfc567178ce944e213385";
// M_FunctionUser 노드 번호다(상수·호출·컬렉션).
constexpr uint64 CallNodeIndex = 1;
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

// 도달 판정의 번역 대상이다(UE 기본 대상 하나 — 시험은 형식 정의를 읽지 않는다).
const material::MaterialTranslationTarget DefaultTargets[] = {
    material::MaterialTranslationTarget{}};

// 판정 대상 공급이다(state = Span<const MaterialTranslationTarget>*).
Result<void> CopyTargets(void* state, Array<material::MaterialTranslationTarget>& out) noexcept {
    for (const material::MaterialTranslationTarget& target :
         *static_cast<const Span<const material::MaterialTranslationTarget>*>(state)) {
        if (auto pushed = out.TryPushBack(target); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void Run(GraphEnv& env, Allocator& allocator, const ExchangeAsset& base, Span<const JsonEdit> edits,
         Attempt& attempt, Span<const material::MaterialTranslationTarget> targets = DefaultTargets,
         bool substrate = false, bool* substrateMode = nullptr) noexcept {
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
    input.loadTargets = &CopyTargets;
    input.targetState = &targets;
    input.substrate = substrate;
    input.substrateMode = substrateMode;
    auto translated = TranslateExchangeMaterialGraph(input, attempt.document, attempt.layout,
                                                     attempt.warnings, attempt.failure);
    attempt.error = translated ? ErrorCode::None : translated.Error();
}

// 함수 그래프·참조가 있는 번역이다(UX4b1b3a). 함수면 설정 번역 없이 기본 traits다.
void RunWith(GraphEnv& env, Allocator& allocator, const ExchangeAsset& base,
             Span<const JsonEdit> edits, Attempt& attempt,
             const OrderedMap<String, AssetId>* references, bool function, bool shared,
             Span<const ExchangeFunctionParameter> functionParameters = {}) noexcept {
    attempt.prepared = Edit(allocator, base, {}, edits, attempt.edited);
    if (!attempt.prepared) {
        return;
    }

    if (!function) {
        ExchangeMaterialSettingsInput settings;
        settings.asset = &attempt.edited.asset;
        settings.registry = &env.objects;
        settings.access = env.access;
        Array<ExchangeSettingWarning> settingWarnings(allocator);
        ExchangeMaterialFailure settingFailure;
        REQUIRE(TranslateExchangeMaterialSettings(settings, attempt.traits, attempt.usage,
                                                  attempt.preview, settingWarnings,
                                                  settingFailure));
    }

    Span<const material::MaterialTranslationTarget> targets = DefaultTargets;
    ExchangeMaterialGraphInput input;
    input.asset = &attempt.edited.asset;
    input.traits = &attempt.traits;
    input.nodeTypes = &env.registry;
    input.catalog = &env.nodes;
    input.registry = &env.objects;
    input.access = env.access;
    input.references = references;
    input.allocator = &allocator;
    input.loadTargets = &CopyTargets;
    input.targetState = &targets;
    input.function = function;
    input.sharedParameters = shared;
    input.functionParameters = functionParameters;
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

// to 노드의 toPin으로 들어오는 연결이 있는가.
bool HasEdgeInto(GraphEnv& env, const Attempt& attempt, const nodegraph::GraphNode* to,
                 StringView toPin) noexcept {
    auto toName = env.names.TryFind(toPin);
    if (to == nullptr || !toName) {
        return false;
    }

    for (const nodegraph::GraphEdge& edge : Main(attempt).edges) {
        if (edge.toNode == to->id && edge.toPin == toName.Value()) {
            return true;
        }
    }

    return false;
}

usize CountWarningKey(const Attempt& attempt, AssetDiagnosticCode code, StringView key) noexcept {
    usize count = 0;
    for (const ExchangeSettingWarning& warning : attempt.warnings) {
        count += warning.code == code && warning.key == key ? 1 : 0;
    }

    return count;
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

// golden M_Golden의 노드 수다(덧붙인 노드의 번호).
constexpr uint64 GoldenNodeCount = 2;

// 하위 그래프 시험 그래프다(UX4b1b4a): K0(Constant3Vector, 주 그래프) → Composite C0("Tint")의
// 입력 "Pin 1"(핀 reroute RI0), 이름 없는 입력(RI1 → "Pin 2"), 안의 Multiply X0(A ← RI0 mask R,
// B ← RI1) → 출력 "Pin 1"(RO0 — 입력 "Pin 1"과 겹쳐 "Pin 1_2") → BaseColor, 안의 주석 N0.
constexpr StringView OneComposite =
    R"([{"name": "K0", "class": "MaterialExpressionConstant3Vector", "position": [-600, 0],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": [1, 1, 1, 0]}, {"name": "", "mask":)"
    R"( [1, 0, 0, 0]}, {"name": "", "mask": [0, 1, 0, 0]}, {"name": "", "mask": [0, 0, 1, 0]}],)"
    R"( "properties": {"Constant": {"R": 0.5, "G": 0.4, "B": 0.3, "A": 1}}},)"
    R"( {"name": "C0", "class": "MaterialExpressionComposite", "position": [-300, 0], "inputs":)"
    R"( [{"name": "Pin 1", "from": {"node": "K0", "output": 0}, "mask": null}, {"name": "None",)"
    R"( "from": null, "mask": null}], "outputs": [{"name": "Pin 1", "mask": null}], "properties":)"
    R"( {"SubgraphName": "Tint", "InputExpressions": {"subobject": "M_Golden:PI"},)"
    R"( "OutputExpressions": {"subobject": "M_Golden:PO"}, "SubgraphExpression": null,)"
    R"( "bCollapsed": true, "Desc": "tint"}},)"
    R"( {"name": "PI", "class": "MaterialExpressionPinBase", "position": [-500, 50], "inputs": [],)"
    R"( "outputs": [{"name": "Pin 1", "mask": null}, {"name": "None", "mask": null}],)"
    R"( "properties": {"PinDirection": "EGPD_Output", "ReroutePins": [{"Name": "Pin 1",)"
    R"( "Expression": {"subobject": "M_Golden:RI0"}}, {"Name": "None", "Expression":)"
    R"( {"subobject": "M_Golden:RI1"}}, {"Name": "Gone", "Expression": null}],)"
    R"( "SubgraphExpression": {"subobject": "M_Golden:C0"}}},)"
    R"( {"name": "PO", "class": "MaterialExpressionPinBase", "position": [100, 50], "inputs":)"
    R"( [{"name": "Pin 1", "from": {"node": "X0", "output": 0}, "mask": null}], "outputs": [],)"
    R"( "properties": {"PinDirection": "EGPD_Input", "ReroutePins": [{"Name": "Pin 1",)"
    R"( "Expression": {"subobject": "M_Golden:RO0"}}], "SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C0"}}},)"
    R"( {"name": "RI0", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": {"node": "K0", "output": 0}, "mask": null}], "outputs":)"
    R"( [{"name": "", "mask": null}], "properties": {"SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C0"}}},)"
    R"( {"name": "RI1", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": null, "mask": null}], "outputs": [{"name": "", "mask": null}],)"
    R"( "properties": {"SubgraphExpression": {"subobject": "M_Golden:C0"}}},)"
    R"( {"name": "RO0", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": {"node": "X0", "output": 0}, "mask": null}], "outputs":)"
    R"( [{"name": "", "mask": null}], "properties": {"SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C0"}}},)"
    R"( {"name": "X0", "class": "MaterialExpressionMultiply", "position": [-200, 50], "inputs":)"
    R"( [{"name": "A", "from": {"node": "RI0", "output": 0}, "mask": [1, 0, 0, 0]}, {"name": "B",)"
    R"( "from": {"node": "RI1", "output": 0}, "mask": null}], "outputs": [{"name": "", "mask":)"
    R"( null}], "properties": {"SubgraphExpression": {"subobject": "M_Golden:C0"}}},)"
    R"( {"name": "N0", "class": "MaterialExpressionComment", "position": [-250, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"Text": "inner", "SizeX": 100, "SizeY": 50,)"
    R"( "SubgraphExpression": {"subobject": "M_Golden:C0"}}}])";

// 중첩 둘과 빈 Composite다: K0 → C1 입력 "In"(RI1) → 안의 C2 입력 "A"(RI2) → 통과 → C2 출력
// "B"(RO2) → C1 출력 "Out"(RO1) → BaseColor. C3은 PinBase가 없는 빈 Composite다.
constexpr StringView NestedComposites =
    R"([{"name": "K0", "class": "MaterialExpressionConstant3Vector", "position": [-600, 0],)"
    R"( "inputs": [], "outputs": [{"name": "", "mask": [1, 1, 1, 0]}, {"name": "", "mask":)"
    R"( [1, 0, 0, 0]}, {"name": "", "mask": [0, 1, 0, 0]}, {"name": "", "mask": [0, 0, 1, 0]}],)"
    R"( "properties": {"Constant": {"R": 0.5, "G": 0.4, "B": 0.3, "A": 1}}},)"
    R"( {"name": "C1", "class": "MaterialExpressionComposite", "position": [-300, 0], "inputs":)"
    R"( [], "outputs": [], "properties": {"SubgraphName": "Outer", "InputExpressions":)"
    R"( {"subobject": "M_Golden:PI1"}, "OutputExpressions": {"subobject": "M_Golden:PO1"}}},)"
    R"( {"name": "PI1", "class": "MaterialExpressionPinBase", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"PinDirection": "EGPD_Output", "ReroutePins": [{"Name":)"
    R"( "In", "Expression": {"subobject": "M_Golden:RI1"}}], "SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C1"}}},)"
    R"( {"name": "PO1", "class": "MaterialExpressionPinBase", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"PinDirection": "EGPD_Input", "ReroutePins": [{"Name":)"
    R"( "Out", "Expression": {"subobject": "M_Golden:RO1"}}], "SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C1"}}},)"
    R"( {"name": "RI1", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": {"node": "K0", "output": 0}, "mask": null}], "outputs":)"
    R"( [{"name": "", "mask": null}], "properties": {"SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C1"}}},)"
    R"( {"name": "RO1", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": {"node": "RO2", "output": 0}, "mask": null}], "outputs":)"
    R"( [{"name": "", "mask": null}], "properties": {"SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C1"}}},)"
    R"( {"name": "C2", "class": "MaterialExpressionComposite", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"SubgraphName": "Inner", "InputExpressions": {"subobject":)"
    R"( "M_Golden:PI2"}, "OutputExpressions": {"subobject": "M_Golden:PO2"},)"
    R"( "SubgraphExpression": {"subobject": "M_Golden:C1"}}},)"
    R"( {"name": "PI2", "class": "MaterialExpressionPinBase", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"PinDirection": "EGPD_Output", "ReroutePins": [{"Name":)"
    R"( "A", "Expression": {"subobject": "M_Golden:RI2"}}], "SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C2"}}},)"
    R"( {"name": "PO2", "class": "MaterialExpressionPinBase", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"PinDirection": "EGPD_Input", "ReroutePins": [{"Name":)"
    R"( "B", "Expression": {"subobject": "M_Golden:RO2"}}], "SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C2"}}},)"
    R"( {"name": "RI2", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": {"node": "RI1", "output": 0}, "mask": null}], "outputs":)"
    R"( [{"name": "", "mask": null}], "properties": {"SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C2"}}},)"
    R"( {"name": "RO2", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
    R"( [{"name": "Input", "from": {"node": "RI2", "output": 0}, "mask": null}], "outputs":)"
    R"( [{"name": "", "mask": null}], "properties": {"SubgraphExpression": {"subobject":)"
    R"( "M_Golden:C2"}}},)"
    R"( {"name": "C3", "class": "MaterialExpressionComposite", "position": [400, 0], "inputs": [],)"
    R"( "outputs": [], "properties": {"SubgraphName": "Empty", "InputExpressions": null,)"
    R"( "OutputExpressions": null}}])";

// 오류 시험의 내보낸 노드 번호다(OneComposite: K0 0, C0 1, PI 2, X0 7, N0 8; NestedComposites:
// C1 1).
constexpr uint64 OneK0 = 0;
constexpr uint64 OneC0 = 1;
constexpr uint64 OnePinBase = 2;
constexpr uint64 OneMultiply = 7;
constexpr uint64 OneComment = 8;
constexpr uint64 NestedOuter = 1;

// base에서 정확히 한 번 나오는 from을 to로 바꾼 사본이다(전체 바꾸기 뒤 안쪽 경로 편집은 쓰지
// 않는다).
bool Variant(StringView base, StringView from, StringView to, String& out) noexcept {
    const usize at = base.Find(from, StringComparison::CaseSensitive);
    if (at == StringView::NotFound ||
        base.Find(from, StringComparison::CaseSensitive, StringSearchDirection::FromStart,
                  at + 1) != StringView::NotFound) {
        return false;
    }

    const usize rest = at + from.ByteCount();
    return out.TryAssign(base.SliceBytes(0, at)) && out.TryAppend(to) &&
           out.TryAppend(base.SliceBytes(rest, base.ByteCount() - rest));
}

// 같은 입력의 두 번역이 같은 구조인가(그래프·노드 id, 경계 key).
bool SameStructure(const Attempt& left, const Attempt& right) noexcept {
    if (left.document.graphs.Size() != right.document.graphs.Size()) {
        return false;
    }

    for (usize index = 0; index < left.document.graphs.Size(); ++index) {
        const nodegraph::Graph& a = left.document.graphs[index];
        const nodegraph::Graph& b = right.document.graphs[index];
        if (!(a.id == b.id) || !(a.ownerNode == b.ownerNode) || a.nodes.Size() != b.nodes.Size() ||
            a.inputs.Size() != b.inputs.Size() || a.outputs.Size() != b.outputs.Size()) {
            return false;
        }

        for (usize at = 0; at < a.nodes.Size(); ++at) {
            if (!(a.nodes[at].id == b.nodes[at].id)) {
                return false;
            }
        }

        for (usize at = 0; at < a.inputs.Size(); ++at) {
            if (!(a.inputs[at].key == b.inputs[at].key)) {
                return false;
            }
        }

        for (usize at = 0; at < a.outputs.Size(); ++at) {
            if (!(a.outputs[at].key == b.outputs[at].key)) {
                return false;
            }
        }
    }

    return true;
}

// 하위 그래프 시험 도우미다. owner가 0이면 주 그래프, 아니면 그 Graph.Collapsed가 가리키는
// 그래프다.
const nodegraph::Graph* GraphOwnedBy(const Attempt& attempt, Guid owner) noexcept {
    for (const nodegraph::Graph& graph : attempt.document.graphs) {
        if (owner == Guid{} ? graph.id == attempt.document.mainGraph : graph.ownerNode == owner) {
            return &graph;
        }
    }

    return nullptr;
}

const nodegraph::GraphNode* NodeIn(GraphEnv& env, const nodegraph::Graph* graph, StringView type,
                                   usize skip = 0) noexcept {
    auto name = env.names.TryFind(type);
    for (usize index = 0; graph != nullptr && name && index < graph->nodes.Size(); ++index) {
        if (graph->nodes[index].type == name.Value() && skip-- == 0) {
            return &graph->nodes[index];
        }
    }

    return nullptr;
}

usize CountIn(GraphEnv& env, const nodegraph::Graph* graph, StringView type) noexcept {
    usize count = 0;
    while (NodeIn(env, graph, type, count) != nullptr) {
        ++count;
    }

    return count;
}

bool EdgeIn(GraphEnv& env, const nodegraph::Graph* graph, const nodegraph::GraphNode* from,
            StringView fromPin, const nodegraph::GraphNode* to, StringView toPin) noexcept {
    auto fromName = env.names.TryFind(fromPin);
    auto toName = env.names.TryFind(toPin);
    if (graph == nullptr || from == nullptr || to == nullptr || !fromName || !toName) {
        return false;
    }

    for (const nodegraph::GraphEdge& edge : graph->edges) {
        if (edge.fromNode == from->id && edge.fromPin == fromName.Value() &&
            edge.toNode == to->id && edge.toPin == toName.Value()) {
            return true;
        }
    }

    return false;
}

const nodegraph::GraphLayout* LayoutFor(const Attempt& attempt,
                                        const nodegraph::Graph* graph) noexcept {
    for (const nodegraph::GraphLayout& placed : attempt.layout.graphs) {
        if (graph != nullptr && placed.graph == graph->id) {
            return &placed;
        }
    }

    return nullptr;
}

// 경계 목록 key가 keys와 같고 타입이 모두 Any인가.
bool BoundaryKeys(GraphEnv& env, const Array<nodegraph::GraphBoundaryPin>& pins,
                  std::initializer_list<StringView> keys) noexcept {
    auto any = env.names.TryFind("Any");
    if (!any || pins.Size() != keys.size()) {
        return false;
    }

    usize index = 0;
    for (StringView key : keys) {
        auto name = env.names.TryFind(key);
        if (!name || !(pins[index].key == name.Value()) || !(pins[index].type == any.Value()) ||
            pins[index].maxEdges != 1) {
            return false;
        }

        ++index;
    }

    return true;
}

// 머티리얼 스키마 진단에 오류가 없는가(임포터가 쓰기 뒤에 하는 검사와 같다).
bool SchemaClean(GraphEnv& env, Allocator& allocator, const Attempt& attempt) noexcept {
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    const nodegraph::GraphReadView view(attempt.document, env.registry);
    if (!env.schema.Validate(view, diagnostics)) {
        return false;
    }

    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return false;
        }
    }

    return true;
}

// UE Guid 덤프({"A": …, "D": …} — 부호 있는 32비트 넷)를 Rocks Guid로 읽는다.
bool ReadDumpedGuid(JsonValue value, Guid& out) noexcept {
    const auto a = value.Find("A").TryGetInt64();
    const auto b = value.Find("B").TryGetInt64();
    const auto c = value.Find("C").TryGetInt64();
    const auto d = value.Find("D").TryGetInt64();
    if (!a || !b || !c || !d) {
        return false;
    }

    out = Guid{(uint64{static_cast<uint32>(a.Value())} << 32) | static_cast<uint32>(b.Value()),
               (uint64{static_cast<uint32>(c.Value())} << 32) | static_cast<uint32>(d.Value())};
    return true;
}

} // namespace

// golden M_Golden: Constant3Vector → BaseColor, ScalarParameter → Roughness. 노드 셋(상수·파라미터·
// 출력), 간선 둘, 파라미터 속성(이름·기본값·ExpressionGUID → parameterId), layout, 같은 입력은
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
        CHECK(Main(first).nodes.Size() == 3 && Main(first).edges.Size() == 2);
        const nodegraph::GraphNode* constant = FindType(env, first, "Material.Constant3");
        const nodegraph::GraphNode* scalar = FindType(env, first, "Material.ScalarParameter");
        const nodegraph::GraphNode* output = FindType(env, first, "Material.Output");
        CHECK(HasEdge(env, first, constant, "Result", output, "BaseColor"));
        CHECK(HasEdge(env, first, scalar, "Result", output, "Roughness"));
        REQUIRE(output != nullptr);
        CHECK(output->inputDefaults.IsEmpty() && SchemaClean(env, allocator, first));
        REQUIRE(scalar != nullptr);
        material::ScalarParameterProperties properties;
        REQUIRE(LoadScalar(env, allocator, *scalar, properties));
        auto roughness = env.names.TryFind("Roughness");
        CHECK(roughness && properties.parameterName == roughness.Value());
        CHECK(properties.defaultValue > 0.59f && properties.defaultValue < 0.61f);
        // GUID는 golden을 다시 만들 때마다 바뀌므로 묶음에서 읽는다(노드 1 = 스칼라 파라미터).
        const JsonValue dumped = bundle.Assets()[golden].data.Find("nodes").At(1);
        REQUIRE(dumped.Find("class").GetString() == "MaterialExpressionScalarParameter");
        Guid expected;
        REQUIRE(ReadDumpedGuid(dumped.Find("properties").Find("ExpressionGUID"), expected));
        CHECK(expected != Guid{} && properties.parameterId == expected);
        CHECK(first.layout.graphs[0].nodes.Size() == 3);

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

// 엔진 LightFunction 머티리얼: EmissiveColor가 출력의 같은 핀에 바로 간다.
// GoldenSubstrate: Substrate 모드·옛 핀 모드·잇는 칸·속성 집합·Decal·Toon·별칭(8.8절 8·9번).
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
        CHECK(CountType(env, lightFunction, "Material.SurfaceLightFunction") == 0);
        CHECK(HasEdge(env, lightFunction, FindType(env, lightFunction, "Material.Constant"),
                      "Result", FindType(env, lightFunction, "Material.Output"), "EmissiveColor"));

        ExchangeBundle substrate(allocator);
        REQUIRE(OpenFixture(allocator, "GoldenSubstrate.rxbundle", substrate));
        const uint32 slab = FindAsset(substrate, SubstratePath);
        REQUIRE(slab < substrate.Assets().Size());
        // Substrate 모드(8.8절 8번): FrontMaterial → Output.Surface, 표면·domain 변환 노드 없음,
        // 읽지 않는 BaseColor는 잇지 않고 경고.
        bool mode = false;
        Attempt front(allocator);
        Run(env, allocator, substrate.Assets()[slab], {}, front, DefaultTargets, true, &mode);
        REQUIRE(front.error == ErrorCode::None);
        CHECK(mode);
        CHECK(CountType(env, front, "Material.SurfaceFromShadingModel") == 0);
        CHECK(HasEdge(env, front, FindType(env, front, "Material.SurfaceVerticalLayer"), "Result",
                      FindType(env, front, "Material.Output"), "Surface"));
        CHECK(CountWarnings(front, AssetDiagnosticCode::InactiveMaterialPin) == 1);

        // 프로젝트 Substrate가 꺼졌으면 옛 핀 모드이고 FrontMaterial이 경고다.
        Attempt legacy(allocator);
        Run(env, allocator, substrate.Assets()[slab], {}, legacy, DefaultTargets, false, &mode);
        REQUIRE(legacy.error == ErrorCode::None);
        CHECK(!mode);
        const nodegraph::GraphNode* legacyOutput = FindType(env, legacy, "Material.Output");
        CHECK(CountType(env, legacy, "Material.SurfaceFromShadingModel") == 0);
        CHECK(HasEdgeInto(env, legacy, legacyOutput, "BaseColor") &&
              !HasEdgeInto(env, legacy, legacyOutput, "Surface"));
        CHECK(CountWarnings(legacy, AssetDiagnosticCode::InactiveMaterialPin) == 1);

        // FrontMaterial이 앞이 끊긴 reroute에만 이어지면 연결 없음이다(옛 핀 모드, 경고 없음).
        const JsonEdit dangling[] = {
            {"data.nodes.+",
             R"({"name": "R0", "class": "MaterialExpressionReroute", "position": [0, 0], "inputs":)"
             R"( [{"name": "", "from": null, "mask": null}], "outputs": [{"name": "", "mask":)"
             R"( null}], "properties": {}})"},
            {"data.outputs.28.from", R"({"node": "R0", "output": 0})"}};
        Attempt rerouted(allocator);
        Run(env, allocator, substrate.Assets()[slab], dangling, rerouted, DefaultTargets, true,
            &mode);
        REQUIRE(rerouted.error == ErrorCode::None);
        CHECK(!mode);
        CHECK(CountWarnings(rerouted, AssetDiagnosticCode::InactiveMaterialPin) == 0);

        // 이름 있는 reroute 사용 → 입력 없는 선언도 연결 없음이다(UE TraceInputsToRealExpression).
        const JsonEdit namedDangling[] = {
            {"data.nodes.+",
             R"({"name": "D0", "class": "MaterialExpressionNamedRerouteDeclaration", "position":)"
             R"( [0, 0], "inputs": [{"name": "Input", "from": null, "mask": null}], "outputs":)"
             R"( [{"name": "", "mask": null}], "properties": {"Name": "R"}})"},
            {"data.nodes.+",
             R"({"name": "U0", "class": "MaterialExpressionNamedRerouteUsage", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties":)"
             R"( {"Declaration": {"subobject": "M_GoldenSubstrate:D0"}}})"},
            {"data.outputs.28.from", R"({"node": "U0", "output": 0})"}};
        Attempt named(allocator);
        Run(env, allocator, substrate.Assets()[slab], namedDangling, named, DefaultTargets, true,
            &mode);
        REQUIRE(named.error == ErrorCode::None);
        CHECK(!mode);

        // domain별 잇는 칸(8.8절 8번 3): DeferredDecal은 BaseColor를 읽지 않고 변환 노드도 없다.
        const JsonEdit decalDomain[] = {{"settings.MaterialDomain", R"("MD_DeferredDecal")"}};
        Attempt substrateDecal(allocator);
        Run(env, allocator, substrate.Assets()[slab], decalDomain, substrateDecal, DefaultTargets,
            true);
        REQUIRE(substrateDecal.error == ErrorCode::None);
        CHECK(CountType(env, substrateDecal, "Material.SurfaceToDecal") == 0);
        CHECK(CountWarnings(substrateDecal, AssetDiagnosticCode::InactiveMaterialPin) == 1);

        // 속성 집합 + Substrate 모드(8.8절 9번 1): SetAttributes가 FrontMaterial 칸을 집합에
        // 넣는다.
        const uint32 attributeAsset = FindAsset(substrate, SubstrateAttributesPath);
        REQUIRE(attributeAsset < substrate.Assets().Size());
        Attempt attributeSet(allocator);
        Run(env, allocator, substrate.Assets()[attributeAsset], {}, attributeSet, DefaultTargets,
            true, &mode);
        REQUIRE(attributeSet.error == ErrorCode::None);
        CHECK(mode);
        const nodegraph::GraphNode* setFront =
            FindType(env, attributeSet, "Material.SetAttributes");
        CHECK(CountType(env, attributeSet, "Material.SetAttributes") == 1);
        CHECK(HasEdge(env, attributeSet, setFront, "Result",
                      FindType(env, attributeSet, "Material.Output"), "Attributes"));
        CHECK(HasEdge(env, attributeSet, FindType(env, attributeSet, "Material.MakeAttributes"),
                      "Result", setFront, "MaterialAttributes"));
        CHECK(HasEdge(env, attributeSet, FindType(env, attributeSet, "Material.SurfaceSlab"),
                      "Result", setFront, FrontAttributePin));
        CHECK(CountType(env, attributeSet, "Material.SurfaceFromAttributes") == 0);
        CHECK(attributeSet.warnings.IsEmpty());

        // 같은 머티리얼의 다른 domain도 속성 집합 칸을 잇는다(UE는 domain이 읽는 속성만 꺼낸다).
        Attempt attributeDecal(allocator);
        Run(env, allocator, substrate.Assets()[attributeAsset], decalDomain, attributeDecal,
            DefaultTargets, true);
        REQUIRE(attributeDecal.error == ErrorCode::None);
        CHECK(CountWarnings(attributeDecal, AssetDiagnosticCode::InactiveMaterialPin) == 0);
        CHECK(HasEdge(env, attributeDecal, FindType(env, attributeDecal, "Material.SetAttributes"),
                      "Result", FindType(env, attributeDecal, "Material.Output"), "Attributes"));

        // Decal domain의 Substrate 그래프(8.8절 9번 5): Slab 사슬 → ConvertToDecal →
        // Output.Surface.
        const JsonEdit convertDecal[] = {
            {"settings.MaterialDomain", R"("MD_DeferredDecal")"},
            {"data.nodes.+",
             R"({"name": "C0", "class": "MaterialExpressionSubstrateConvertToDecal", "position":)"
             R"( [0, 0], "inputs": [{"name": "DecalMaterial", "from": {"node":)"
             R"( "MaterialExpressionSubstrateVerticalLayering_0", "output": 0}, "mask": null},)"
             R"( {"name": "Coverage", "from": null, "mask": null}], "outputs": [{"name": "",)"
             R"( "mask": null}], "properties": {}})"},
            {"data.outputs.28.from", R"({"node": "C0", "output": 0})"}};
        Attempt converted(allocator);
        Run(env, allocator, substrate.Assets()[slab], convertDecal, converted, DefaultTargets,
            true);
        REQUIRE(converted.error == ErrorCode::None);
        const nodegraph::GraphNode* convertedDecal =
            FindType(env, converted, "Material.SurfaceToDecal");
        CHECK(CountType(env, converted, "Material.SurfaceToDecal") == 1);
        CHECK(HasEdge(env, converted, FindType(env, converted, "Material.SurfaceVerticalLayer"),
                      "Result", convertedDecal, "DecalMaterial"));
        CHECK(HasEdge(env, converted, convertedDecal, "Result",
                      FindType(env, converted, "Material.Output"), "Surface"));

        // Toon BSDF는 Material.SurfaceToon이 된다(ToonShading 스펙).
        const JsonEdit toon[] = {
            {"data.nodes.+",
             R"({"name": "T0", "class": "MaterialExpressionSubstrateToonBSDF", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {}})"},
            {"data.outputs.28.from", R"({"node": "T0", "output": 0})"}};
        Attempt toonRun(allocator);
        Run(env, allocator, substrate.Assets()[slab], toon, toonRun, DefaultTargets, true);
        REQUIRE(toonRun.error == ErrorCode::None);
        CHECK(CountType(env, toonRun, "Material.SurfaceToon") == 1);
        CHECK(HasEdge(env, toonRun, FindType(env, toonRun, "Material.SurfaceToon"), "Result",
                      FindType(env, toonRun, "Material.Output"), "Surface"));

        // bUseSSSDiffusion(8.8절 9번 3): Substrate 프로젝트는 버리고, 꺼진 프로젝트의 참은 경고다.
        CHECK(CountWarningKey(front, AssetDiagnosticCode::UnsupportedSetting, "bUseSSSDiffusion") ==
              0);
        CHECK(CountWarningKey(legacy, AssetDiagnosticCode::UnsupportedSetting,
                              "bUseSSSDiffusion") == 2);
        const JsonEdit diffusionOff[] = {{"data.nodes.0.properties.bUseSSSDiffusion", "false"},
                                         {"data.nodes.2.properties.bUseSSSDiffusion", "false"}};
        Attempt diffusionRun(allocator);
        Run(env, allocator, substrate.Assets()[slab], diffusionOff, diffusionRun, DefaultTargets,
            false);
        REQUIRE(diffusionRun.error == ErrorCode::None);
        CHECK(CountWarningKey(diffusionRun, AssetDiagnosticCode::UnsupportedSetting,
                              "bUseSSSDiffusion") == 0);

        // 핀 별칭(8.8절 9번 2): Slab ` (Disabled)` 접미를 떼고, ShadingModels 9번은 번호로 맞춘다.
        const JsonEdit glint[] = {
            {"data.nodes.0.inputs.16.from",
             R"({"node": "MaterialExpressionConstant3Vector_2", "output": 0})"}};
        Attempt glintRun(allocator);
        Run(env, allocator, substrate.Assets()[slab], glint, glintRun, DefaultTargets, true);
        REQUIRE(glintRun.error == ErrorCode::None);
        // Slab 둘 중 어느 쪽이든(정규화가 순서를 정한다) 하나에 들어온다.
        CHECK(HasEdgeInto(env, glintRun, FindType(env, glintRun, "Material.SurfaceSlab"),
                          "GlintValue") ||
              HasEdgeInto(env, glintRun, FindType(env, glintRun, "Material.SurfaceSlab", 1),
                          "GlintValue"));
        const JsonEdit shadingModels[] = {
            {"data.nodes.+",
             R"({"name": "S0", "class": "MaterialExpressionSubstrateShadingModels", "position":)"
             R"( [0, 0], "inputs": [{"name": "BaseColor", "from": null, "mask": null}, {"name":)"
             R"( "Metallic", "from": null, "mask": null}, {"name": "Specular", "from": null,)"
             R"( "mask": null}, {"name": "Roughness", "from": null, "mask": null}, {"name":)"
             R"( "Anisotropy", "from": null, "mask": null}, {"name": "Emissive Color", "from":)"
             R"( null, "mask": null}, {"name": "Normal", "from": null, "mask": null}, {"name":)"
             R"( "Tangent", "from": null, "mask": null}, {"name": "Subsurface Color", "from":)"
             R"( null, "mask": null}, {"name": "Unused", "from": {"node":)"
             R"( "MaterialExpressionConstant3Vector_2", "output": 0}, "mask": null}], "outputs":)"
             R"( [{"name": "", "mask": null}], "properties": {}})"},
            {"data.outputs.28.from", R"({"node": "S0", "output": 0})"}};
        Attempt shadingRun(allocator);
        // 같은 9번 입력이 ShadingModel 핀 연결이면 `Custom0`이다(번호로 맞추므로 결과가 같다).
        Attempt custom(allocator);
        JsonEdit customEdits[3] = {
            shadingModels[0], shadingModels[1], {"data.nodes.6.inputs.9.name", R"("Custom0")"}};
        Run(env, allocator, substrate.Assets()[slab], customEdits, custom, DefaultTargets, true);
        REQUIRE(custom.error == ErrorCode::None);
        CHECK(HasEdgeInto(env, custom, FindType(env, custom, "Material.SurfaceFromShadingModel"),
                          "ClearCoat"));

        Run(env, allocator, substrate.Assets()[slab], shadingModels, shadingRun, DefaultTargets,
            true);
        REQUIRE(shadingRun.error == ErrorCode::None);
        CHECK(HasEdgeInto(env, shadingRun,
                          FindType(env, shadingRun, "Material.SurfaceFromShadingModel"),
                          "ClearCoat"));

        // 같은 묶음의 M_Golden(FrontMaterial 없음)은 Substrate 프로젝트에서도 옛 핀 모드다.
        const uint32 classic = FindAsset(substrate, SubstrateClassicPath);
        REQUIRE(classic < substrate.Assets().Size());
        Attempt classicRun(allocator);
        Run(env, allocator, substrate.Assets()[classic], {}, classicRun, DefaultTargets, true,
            &mode);
        REQUIRE(classicRun.error == ErrorCode::None);
        CHECK(!mode);
        CHECK(Main(classicRun).nodes.Size() == 3);

        // Decal domain도 같은 핀이다(변환 노드 없음).
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const uint32 golden = FindAsset(bundle, GoldenMaterialPath);
        const JsonEdit decalEdit[] = {{"settings.MaterialDomain", R"("MD_DeferredDecal")"}};
        Attempt decal(allocator);
        Run(env, allocator, bundle.Assets()[golden], decalEdit, decal);
        REQUIRE(decal.error == ErrorCode::None);
        CHECK(CountType(env, decal, "Material.SurfaceToDecal") == 0);
        CHECK(HasEdge(env, decal, FindType(env, decal, "Material.Constant3"), "Result",
                      FindType(env, decal, "Material.Output"), "BaseColor"));

        // 속성 집합 + DefaultLit 아닌 ShadingModel은 traits.shadingModel이다(UXR18 — 숨은 변환이
        // 읽는다, 표면 노드 없음).
        const JsonEdit attributes[] = {{"settings.bUseMaterialAttributes", "true"},
                                       {"settings.ShadingModel", R"("MSM_Unlit")"}};
        Attempt unlit(allocator);
        Run(env, allocator, bundle.Assets()[golden], attributes, unlit);
        REQUIRE(unlit.error == ErrorCode::None);
        CHECK(unlit.traits.shadingModel == material::ShadingModelPreset::Unlit);
        CHECK(CountType(env, unlit, "Material.SurfaceFromShadingModel") == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// Substrate 연산 사슬 편집이다: 이름 W0…, W0의 입력은 VerticalLayering(연산 3개·깊이 2), 끝 노드가
// FrontMaterial이다(8.8절 9번 4). weight면 Weight(연산 1개씩 더함), 아니면 parameter blending Add.
struct ChainEdits {
    explicit ChainEdits(Allocator& allocator) noexcept : text(allocator), edits(allocator) {
    }

    StringBuilder<8192> text;
    Array<JsonEdit> edits;
};

constexpr usize MaxChain = 64;
constexpr StringView ChainBase = "MaterialExpressionSubstrateVerticalLayering_0";
constexpr StringView ChainSlab = "MaterialExpressionSubstrateSlabBSDF_1";

bool MakeChain(Allocator& allocator, ChainEdits& out, usize length, bool weight,
               StringView last = {}) noexcept {
    if (length == 0 || length > MaxChain) {
        return false;
    }

    usize ends[MaxChain + 1] = {};
    for (usize at = 0; at < length; ++at) {
        StringBuilder<64> previous(allocator);
        const bool named = static_cast<bool>(at == 0 ? previous.TryAppendFormat("{}", ChainBase)
                                                     : previous.TryAppendFormat("W{}", at - 1));
        if (!named) {
            return false;
        }

        const bool written = static_cast<bool>(
            weight
                ? out.text.TryAppendFormat(
                      R"({{"name": "W{}", "class": "MaterialExpressionSubstrateWeight",)"
                      R"( "position": [0, 0], "inputs": [{{"name": "A", "from": {{"node": "{}",)"
                      R"( "output": 0}}, "mask": null}}, {{"name": "Weight", "from": null,)"
                      R"( "mask": null}}], "outputs": [{{"name": "", "mask": null}}],)"
                      R"( "properties": {{}}}})",
                      at, previous.View())
                : out.text.TryAppendFormat(
                      R"({{"name": "W{}", "class": "MaterialExpressionSubstrateAdd", "position":)"
                      R"( [0, 0], "inputs": [{{"name": "A", "from": {{"node": "{}", "output":)"
                      R"( 0}}, "mask": null}}, {{"name": "B", "from": {{"node": "{}", "output":)"
                      R"( 0}}, "mask": null}}], "outputs": [{{"name": "", "mask": null}}],)"
                      R"( "properties": {{"bUseParameterBlending": true}}}})",
                      at, previous.View(), ChainSlab));
        if (!written) {
            return false;
        }

        ends[at + 1] = out.text.View().ByteCount();
    }

    const usize outputStart = out.text.View().ByteCount();
    const bool output = static_cast<bool>(
        last.IsEmpty() ? out.text.TryAppendFormat(R"({{"node": "W{}", "output": 0}})", length - 1)
                       : out.text.TryAppendFormat(R"({{"node": "{}", "output": 0}})", last));
    if (!output) {
        return false;
    }

    const StringView all = out.text.View();
    for (usize at = 0; at < length; ++at) {
        if (!out.edits.TryPushBack(
                JsonEdit{"data.nodes.+", all.SliceBytes(ends[at], ends[at + 1] - ends[at])})) {
            return false;
        }
    }

    return static_cast<bool>(out.edits.TryPushBack(JsonEdit{
        "data.outputs.28.from", all.SliceBytes(outputStart, all.ByteCount() - outputStart)}));
}

// 한도 실패의 detail(연산 수 << 32 | 깊이)이다. 한도 실패가 아니면 0.
uint64 LimitDetail(const Attempt& attempt) noexcept {
    return attempt.error == ErrorCode::Unsupported &&
                   attempt.failure.code == AssetDiagnosticCode::SubstrateLimitExceeded
               ? attempt.failure.detail
               : 0;
}

constexpr uint64 LimitShift = 32;

} // namespace

// Substrate 한도(8.8절 9번 4 — 개정 53부터 실패): 연산 15개는 성공·16개 실패, parameter blending
// 사슬은 연산 1개로 접히고 깊이 48은 성공·49는 실패, 분기 노드는 입력 쪽 최대, ConvertToDecal은 늘
// 접고, 꺼진 프로젝트(옛 핀 모드)는 세지 않는다.
TEST(UnrealExchange_MaterialGraphSubstrateLimits) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle substrate(allocator);
        REQUIRE(OpenFixture(allocator, "GoldenSubstrate.rxbundle", substrate));
        const uint32 slab = FindAsset(substrate, SubstratePath);
        REQUIRE(slab < substrate.Assets().Size());
        const ExchangeAsset& asset = substrate.Assets()[slab];

        struct Case {
            usize length;
            bool weight;
            uint64 detail;
        };
        const Case cases[] = {
            {12, true, 0},
            {13, true, (16ull << LimitShift) | 15},
            {46, false, 0},
            {47, false, (1ull << LimitShift) | 49},
        };
        for (const Case& item : cases) {
            ChainEdits chain(allocator);
            REQUIRE(MakeChain(allocator, chain, item.length, item.weight));
            Attempt attempt(allocator);
            Run(env, allocator, asset, chain.edits.View(), attempt, DefaultTargets, true);
            CHECK(attempt.prepared && LimitDetail(attempt) == item.detail);
            CHECK((attempt.error == ErrorCode::None) == (item.detail == 0));
        }

        // 분기: True 쪽 사슬(연산 16개)과 False 쪽 VerticalLayering(3개) 중 최대다.
        ChainEdits branched(allocator);
        REQUIRE(MakeChain(allocator, branched, 13, true, "X0"));
        REQUIRE(branched.edits.TryPushBack(JsonEdit{
            "data.nodes.+",
            R"({"name": "X0", "class": "MaterialExpressionStaticSwitch", "position": [0, 0],)"
            R"( "inputs": [{"name": "True", "from": {"node": "W12", "output": 0}, "mask": null},)"
            R"( {"name": "False", "from": {"node": "MaterialExpressionSubstrateVerticalLayering_0",)"
            R"( "output": 0}, "mask": null}, {"name": "Value", "from": null, "mask": null}],)"
            R"( "outputs": [{"name": "", "mask": null}], "properties": {}})"}));
        Attempt switched(allocator);
        Run(env, allocator, asset, branched.edits.View(), switched, DefaultTargets, true);
        CHECK(LimitDetail(switched) == ((16ull << LimitShift) | 15));

        // ConvertToDecal은 늘 parameter blending이라 아래 사슬(연산 16개)을 하나로 접는다.
        ChainEdits decal(allocator);
        REQUIRE(MakeChain(allocator, decal, 13, true, "C0"));
        REQUIRE(
            decal.edits.TryPushBack(JsonEdit{"settings.MaterialDomain", R"("MD_DeferredDecal")"}));
        REQUIRE(decal.edits.TryPushBack(JsonEdit{
            "data.nodes.+",
            R"({"name": "C0", "class": "MaterialExpressionSubstrateConvertToDecal", "position":)"
            R"( [0, 0], "inputs": [{"name": "DecalMaterial", "from": {"node": "W12", "output": 0},)"
            R"( "mask": null}, {"name": "Coverage", "from": null, "mask": null}], "outputs":)"
            R"( [{"name": "", "mask": null}], "properties": {}})"}));
        Attempt decalRun(allocator);
        Run(env, allocator, asset, decal.edits.View(), decalRun, DefaultTargets, true);
        CHECK(decalRun.error == ErrorCode::None);

        // Substrate가 꺼진 프로젝트(옛 핀 모드)는 세지 않는다.
        ChainEdits legacy(allocator);
        REQUIRE(MakeChain(allocator, legacy, 13, true));
        Attempt legacyRun(allocator);
        Run(env, allocator, asset, legacy.edits.View(), legacyRun, DefaultTargets, false);
        CHECK(legacyRun.error == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 번역 못 한 노드: 닿으면 실패(detail = 닿은 수), 닿지 않으면 빼고 경고. 연결 mask가 출력 mask와
// 다르면 ComponentMask, 모르는 속성은 경고, 짝 없는 연결은 형식 위반.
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
        CHECK(Main(unreached).nodes.Size() == 2);

        // 구조로는 닿지만 판정 번역으로는 닿지 않는다: 불투명 머티리얼의 OpacityMask(출력 칸만 —
        // V5 비활성 핀, UX4b1b4b 4). 노드를 빼고 경고만 남긴다.
        const JsonEdit inactiveEdit[] = {
            {"data.nodes.0.class", R"("MaterialExpressionBogus")"},
            {"data.outputs.0.from", "null"},
            {"data.outputs.9.from",
             R"({"node": "MaterialExpressionConstant3Vector_0", "output": 0})"}};
        Attempt inactive(allocator);
        Run(env, allocator, golden, inactiveEdit, inactive);
        REQUIRE(inactive.error == ErrorCode::None);
        CHECK(CountWarnings(inactive, AssetDiagnosticCode::UntranslatedMaterialNode) == 1);
        CHECK(Main(inactive).nodes.Size() == 2);

        // shading model이 읽지 않는 핀 아래도 닿지 않는다(Unlit의 BaseColor — UX11).
        const JsonEdit unlitEdit[] = {{"data.nodes.0.class", R"("MaterialExpressionBogus")"},
                                      {"settings.ShadingModel", R"("MSM_Unlit")"}};
        Attempt unlit(allocator);
        Run(env, allocator, golden, unlitEdit, unlit);
        CHECK(unlit.error == ErrorCode::None &&
              CountWarnings(unlit, AssetDiagnosticCode::UntranslatedMaterialNode) == 1);

        // 판정 대상이 없으면 호출 오류다.
        Attempt noTargets(allocator);
        Run(env, allocator, golden, bogus, noTargets, {});
        CHECK(noTargets.error == ErrorCode::InvalidArgument);

        const JsonEdit maskEdit[] = {{"data.outputs.0.mask", "[1, 0, 0, 0]"}};
        Attempt masked(allocator);
        Run(env, allocator, golden, maskEdit, masked);
        REQUIRE(masked.error == ErrorCode::None);
        const nodegraph::GraphNode* mask = FindType(env, masked, "Material.ComponentMask");
        CHECK(HasEdge(env, masked, FindType(env, masked, "Material.Constant3"), "Result", mask,
                      "Input"));
        CHECK(HasEdge(env, masked, mask, "Result", FindType(env, masked, "Material.Output"),
                      "BaseColor"));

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

namespace {

// UE 출력 칸(golden outputs 번호)과 그 칸이 가는 Material.Output 핀이다.
struct OutputLink {
    StringView path;
    StringView pin;
};

constexpr OutputLink OutputLinks[] = {
    {"data.outputs.0.from", "BaseColor"},
    {"data.outputs.1.from", "Metallic"},
    {"data.outputs.2.from", "Specular"},
    {"data.outputs.3.from", "Roughness"},
    {"data.outputs.4.from", "Anisotropy"},
    {"data.outputs.5.from", "Normal"},
    {"data.outputs.6.from", "Tangent"},
    {"data.outputs.7.from", "EmissiveColor"},
    {"data.outputs.8.from", "Opacity"},
    {"data.outputs.9.from", "OpacityMask"},
    {"data.outputs.10.from", "WorldPositionOffset"},
    {"data.outputs.11.from", "Displacement"},
    {"data.outputs.12.from", "SubsurfaceColor"},
    {"data.outputs.13.from", "CustomData0"},
    {"data.outputs.14.from", "CustomData1"},
    {"data.outputs.15.from", "AmbientOcclusion"},
    {"data.outputs.16.from", "Refraction"},
    {"data.outputs.17.from", "CustomizedUv0"},
    {"data.outputs.18.from", "CustomizedUv1"},
    {"data.outputs.19.from", "CustomizedUv2"},
    {"data.outputs.20.from", "CustomizedUv3"},
    {"data.outputs.21.from", "CustomizedUv4"},
    {"data.outputs.22.from", "CustomizedUv5"},
    {"data.outputs.23.from", "CustomizedUv6"},
    {"data.outputs.24.from", "CustomizedUv7"},
    {"data.outputs.25.from", "PixelDepthOffset"},
    {"data.outputs.26.from", "ShadingModel"},
    {"data.outputs.27.from", "SurfaceThickness"},
};

constexpr StringView FromConstant3 =
    R"({"node": "MaterialExpressionConstant3Vector_0", "output": 0})";
constexpr StringView FromScalar = R"({"node": "MaterialExpressionScalarParameter_0", "output": 0})";

// Output 노드 pin의 저장된 값이다. 없거나 읽지 못하면 성분 수 0이다.
material::MaterialPinValue OutputValue(GraphEnv& env, Allocator& allocator, const Attempt& attempt,
                                       StringView pin) noexcept {
    material::MaterialPinValue value;
    value.componentCount = 0;
    const nodegraph::GraphNode* output = FindType(env, attempt, "Material.Output");
    auto key = env.names.TryFind(pin);
    auto lease = env.types.AcquireValueType(GeneratedType<material::MaterialPinValue>::Id(),
                                            TypeKind::Struct);
    if (output == nullptr || !key || !lease) {
        return value;
    }

    for (const nodegraph::PinValueEntry& entry : output->inputDefaults) {
        if (entry.pin == key.Value()) {
            CHECK(LoadStructRecord(allocator, env.objects, env.access, entry.value.bytes.View(),
                                   lease.Value(), &value));
        }
    }

    return value;
}

bool SameValue(const material::MaterialPinValue& value, uint8 count, float x, float y = 0.0f,
               float z = 0.0f) noexcept {
    return value.componentCount == count && value.x == x && value.y == y && value.z == z;
}

bool TranslateAttempt(GraphEnv& env, Allocator& allocator, const Attempt& attempt,
                      material::MaterialTranslation& out) noexcept {
    const material::MaterialTranslationInput input{attempt.document, env.nodes, env.names,
                                                   attempt.traits, Guid{1, 2}};
    return material::TranslateMaterial(allocator, input, out).IsOk() && out.succeeded;
}

// 두 값의 식이 같은가다(형·연산·즉시값·인자를 끝까지 — 출처 자리는 보지 않는다).
bool SameExpression(const material::MaterialTranslation& left, material::IrValueId leftId,
                    const material::MaterialTranslation& right,
                    material::IrValueId rightId) noexcept {
    if (leftId == material::NoIrValue || rightId == material::NoIrValue) {
        return leftId == rightId;
    }

    const material::IrValue& a = left.module.Values()[leftId];
    const material::IrValue& b = right.module.Values()[rightId];
    if (!(a.type == b.type) || a.op != b.op || a.operandCount != b.operandCount) {
        return false;
    }

    for (usize slot = 0; slot < material::IrImmediateSlots; ++slot) {
        if (a.immediate[slot] != b.immediate[slot]) {
            return false;
        }
    }

    for (usize index = 0; index < a.operandCount; ++index) {
        if (!SameExpression(left, a.operands[index], right, b.operands[index])) {
            return false;
        }
    }

    return true;
}

// Output의 고전 핀 연결을 UX11 전 모양(SurfaceFromShadingModel을 거쳐 Surface로)으로 바꾼다.
bool MakePresetShape(GraphEnv& env, Allocator& allocator, Attempt& attempt) noexcept {
    const nodegraph::GraphNode* output = FindType(env, attempt, "Material.Output");
    auto type = env.names.TryIntern("Material.SurfaceFromShadingModel");
    auto result = env.names.TryIntern("Result");
    auto surfacePin = env.names.TryIntern("Surface");
    auto lease = env.types.AcquireValueType(
        GeneratedType<material::SurfaceFromShadingModelProperties>::Id(), TypeKind::Struct);
    if (output == nullptr || !type || !result || !surfacePin || !lease) {
        return false;
    }

    material::SurfaceFromShadingModelProperties properties;
    properties.shadingModelOverride = attempt.traits.shadingModel;
    auto record = SaveStructRecord(allocator, env.objects, env.access, lease.Value(), &properties);
    const material::MaterialNodeDefinition* definition = env.nodes.Find(type.Value());
    if (!record || definition == nullptr) {
        return false;
    }

    const Guid outputId = output->id;
    nodegraph::GraphNode surface(allocator);
    surface.id = Guid{3, 4};
    surface.type = type.Value();
    surface.typeSchemaVersion = definition->schemaVersion;
    nodegraph::Graph& graph = attempt.document.graphs[0];
    for (nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.toNode == outputId) {
            edge.toNode = surface.id;
        }
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = surface.id;
    edge.fromPin = result.Value();
    edge.toNode = outputId;
    edge.toPin = surfacePin.Value();
    return surface.properties.bytes.TryAppend(record.Value().View()) &&
           graph.nodes.TryPushBack(Move(surface)) && graph.edges.TryPushBack(edge);
}

} // namespace

// 출력 칸마다 Material.Output의 같은 핀 하나로 바로 간다(UX11 — 다섯 영역 모두 변환 노드 없음).
// 속성 집합과 개별 핀은 하나만 잇고 나머지는 경고다.
TEST(UnrealExchange_MaterialGraphOutputs) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        for (const OutputLink& link : OutputLinks) {
            // golden이 이은 두 칸(0·3)을 끊고 link만 잇는다. 같은 칸이면 앞의 편집이 이긴다.
            const JsonEdit edits[] = {{link.path, FromScalar},
                                      {"settings.ShadingModel", R"("MSM_FromMaterialExpression")"},
                                      {"data.outputs.0.from", "null"},
                                      {"data.outputs.0.mask", "null"},
                                      {"data.outputs.3.from", "null"}};
            Attempt attempt(allocator);
            Run(env, allocator, golden, edits, attempt);
            REQUIRE(attempt.error == ErrorCode::None);
            CHECK(HasEdge(env, attempt, FindType(env, attempt, "Material.ScalarParameter"),
                          "Result", FindType(env, attempt, "Material.Output"), link.pin));
            CHECK(Main(attempt).nodes.Size() == 3 && Main(attempt).edges.Size() == 1);
            CHECK(attempt.warnings.IsEmpty());
        }

        const JsonEdit opacityMask[] = {{"data.outputs.8.from", FromConstant3},
                                        {"data.outputs.8.mask", "[1, 0, 0, 0]"}};
        Attempt opacity(allocator);
        Run(env, allocator, golden, opacityMask, opacity);
        REQUIRE(opacity.error == ErrorCode::None);
        CHECK(CountType(env, opacity, "Material.ComponentMask") == 1);
        CHECK(HasEdge(env, opacity, FindType(env, opacity, "Material.ComponentMask"), "Result",
                      FindType(env, opacity, "Material.Output"), "Opacity"));

        // ShadingModel 핀은 FromMaterialExpression일 때만 잇는다. Decal은 DefaultLit이라 아니다.
        const JsonEdit unlitPin[] = {{"settings.ShadingModel", R"("MSM_Unlit")"},
                                     {"data.outputs.26.from", FromScalar}};
        Attempt unlit(allocator);
        Run(env, allocator, golden, unlitPin, unlit);
        REQUIRE(unlit.error == ErrorCode::None);
        CHECK(!HasEdgeInto(env, unlit, FindType(env, unlit, "Material.Output"), "ShadingModel"));
        const JsonEdit decalPin[] = {{"settings.ShadingModel", R"("MSM_FromMaterialExpression")"},
                                     {"settings.MaterialDomain", R"("MD_DeferredDecal")"},
                                     {"data.outputs.26.from", FromScalar}};
        Attempt decal(allocator);
        Run(env, allocator, golden, decalPin, decal);
        REQUIRE(decal.error == ErrorCode::None);
        CHECK(!HasEdgeInto(env, decal, FindType(env, decal, "Material.Output"), "ShadingModel"));

        // 영역이 읽지 않는 칸(PostProcess의 BaseColor)도 그대로 잇고, 번역이 경고하며 버린다.
        struct DomainCase {
            StringView domain;
            StringView blend;
        };
        constexpr DomainCase Domains[] = {{R"("MD_PostProcess")", R"("BLEND_Opaque")"},
                                          {R"("MD_LightFunction")", R"("BLEND_Opaque")"},
                                          {R"("MD_UI")", R"("BLEND_Opaque")"},
                                          {R"("MD_Volume")", R"("BLEND_Additive")"},
                                          {R"("MD_DeferredDecal")", R"("BLEND_Translucent")"}};
        for (const DomainCase& item : Domains) {
            const JsonEdit edits[] = {{"settings.MaterialDomain", item.domain},
                                      {"settings.BlendMode", item.blend},
                                      {"data.outputs.7.from", FromConstant3}};
            Attempt attempt(allocator);
            Run(env, allocator, golden, edits, attempt);
            REQUIRE(attempt.error == ErrorCode::None);
            const nodegraph::GraphNode* output = FindType(env, attempt, "Material.Output");
            CHECK(HasEdgeInto(env, attempt, output, "BaseColor") &&
                  HasEdgeInto(env, attempt, output, "Roughness") &&
                  HasEdgeInto(env, attempt, output, "EmissiveColor"));
            CHECK(Main(attempt).nodes.Size() == 3 && attempt.warnings.IsEmpty());
            material::MaterialTranslation translation(allocator);
            CHECK(TranslateAttempt(env, allocator, attempt, translation));
        }

        // 속성 집합이면 개별 핀은 경고하고 버린다.
        const JsonEdit attributeSet[] = {{"settings.bUseMaterialAttributes", "true"}};
        Attempt attributes(allocator);
        Run(env, allocator, golden, attributeSet, attributes);
        REQUIRE(attributes.error == ErrorCode::None);
        CHECK(Main(attributes).edges.IsEmpty());
        CHECK(CountWarningKey(attributes, AssetDiagnosticCode::UnsupportedSetting, "BaseColor") ==
              1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// UseConstant 값(UX11): Output의 핀 값이 되고 노드·간선은 없다. 상수가 연결보다 우선이고, 핀 폭에
// 맞추며, 기본값과 같으면 쓰지 않고, 값을 받지 않는 핀의 상수는 버린다.
TEST(UnrealExchange_MaterialGraphOutputConstants) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        const JsonEdit constants[] = {
            {"data.outputs.0.constant", R"({"R": 0.5, "G": 0.25, "B": 0.125, "A": 1})"},
            {"data.outputs.1.constant", "0"},
            {"data.outputs.3.constant", "0.25"},
            {"data.outputs.5.constant", R"({"X": 0, "Y": 1, "Z": 0})"},
            {"data.outputs.16.constant", "1.5"}};
        Attempt constant(allocator);
        Run(env, allocator, golden, constants, constant);
        REQUIRE(constant.error == ErrorCode::None);
        CHECK(constant.warnings.IsEmpty() && Main(constant).edges.IsEmpty());
        CHECK(CountType(env, constant, "Material.Constant") == 0 &&
              CountType(env, constant, "Material.Constant3") == 1);
        CHECK(
            SameValue(OutputValue(env, allocator, constant, "BaseColor"), 3, 0.5f, 0.25f, 0.125f));
        CHECK(SameValue(OutputValue(env, allocator, constant, "Roughness"), 1, 0.25f));
        CHECK(SameValue(OutputValue(env, allocator, constant, "Normal"), 3, 0.0f, 1.0f, 0.0f));
        // Refraction은 UE에서 수 하나다. Rocks 핀은 세 성분이라 번역이 넓힌다.
        CHECK(SameValue(OutputValue(env, allocator, constant, "Refraction"), 1, 1.5f));
        const nodegraph::GraphNode* output = FindType(env, constant, "Material.Output");
        REQUIRE(output != nullptr);
        CHECK(output->inputDefaults.Size() == 4);
        CHECK(SchemaClean(env, allocator, constant));
        material::MaterialTranslation translation(allocator);
        CHECK(TranslateAttempt(env, allocator, constant, translation));

        // 값을 받지 않는 핀: 상수만 있으면 아무것도 쓰지 않고, 연결이 있으면 연결을 쓴다.
        const JsonEdit ignoredEdit[] = {{"data.outputs.4.constant", "1"},
                                        {"data.outputs.10.constant", R"({"X": 1, "Y": 1, "Z": 1})"},
                                        {"data.outputs.11.constant", "1"},
                                        {"data.outputs.17.constant", R"({"X": 1, "Y": 1})"},
                                        {"data.outputs.25.from", FromScalar},
                                        {"data.outputs.25.constant", "1"}};
        Attempt ignored(allocator);
        Run(env, allocator, golden, ignoredEdit, ignored);
        REQUIRE(ignored.error == ErrorCode::None);
        output = FindType(env, ignored, "Material.Output");
        REQUIRE(output != nullptr);
        CHECK(output->inputDefaults.IsEmpty() && ignored.warnings.IsEmpty());
        CHECK(HasEdgeInto(env, ignored, output, "PixelDepthOffset"));

        // TwoSidedFoliage는 비어 있는 SubsurfaceColor가 검정이다(UE — 핀 기본값은 흰색). 명시 값과
        // 연결은 그대로고, 그래프가 shading model을 고르면 UE가 모은 집합을 본다.
        const JsonEdit foliageEdit[] = {{"settings.ShadingModel", R"("MSM_TwoSidedFoliage")"}};
        const JsonEdit foliageWhite[] = {
            foliageEdit[0], {"data.outputs.12.constant", R"({"R": 1, "G": 1, "B": 1, "A": 1})"}};
        const JsonEdit foliageLinked[] = {foliageEdit[0], {"data.outputs.12.from", FromConstant3}};
        const JsonEdit foliageDecal[] = {foliageEdit[0],
                                         {"settings.MaterialDomain", R"("MD_DeferredDecal")"}};
        const JsonEdit mixedModels[] = {
            {"settings.ShadingModel", R"("MSM_FromMaterialExpression")"},
            {"settings.ShadingModels.ShadingModelField", "66"}};
        const JsonEdit otherModels[] = {mixedModels[0],
                                        {"settings.ShadingModels.ShadingModelField", "6"}};
        struct FoliageCase {
            Span<const JsonEdit> edits;
            bool black;
        };
        const FoliageCase foliageCases[] = {{foliageEdit, true},    {foliageWhite, false},
                                            {foliageLinked, false}, {foliageDecal, false},
                                            {mixedModels, true},    {otherModels, false}};
        for (const FoliageCase& item : foliageCases) {
            Attempt foliage(allocator);
            Run(env, allocator, golden, item.edits, foliage);
            REQUIRE(foliage.error == ErrorCode::None);
            CHECK(SameValue(OutputValue(env, allocator, foliage, "SubsurfaceColor"),
                            item.black ? 3 : 0, 0.0f));
        }

        // 폭이 맞지 않는 모양은 경고하고 버린다.
        const JsonEdit malformedEdit[] = {{"data.outputs.0.constant", "[1, 2]"},
                                          {"data.outputs.1.constant", "[1, 2, 3]"},
                                          {"data.outputs.2.constant", R"("half")"}};
        Attempt malformed(allocator);
        Run(env, allocator, golden, malformedEdit, malformed);
        REQUIRE(malformed.error == ErrorCode::None);
        output = FindType(env, malformed, "Material.Output");
        REQUIRE(output != nullptr);
        CHECK(output->inputDefaults.IsEmpty());
        CHECK(CountWarnings(malformed, AssetDiagnosticCode::UnsupportedSetting) == 3);

        // 상수는 연결이 아니다: decal은 이은 속성만 쓴다(UE).
        const JsonEdit decalLinks[] = {{"settings.MaterialDomain", R"("MD_DeferredDecal")"},
                                       {"settings.BlendMode", R"("BLEND_Translucent")"},
                                       {"data.outputs.3.from", "null"}};
        const JsonEdit decalConstants[] = {
            decalLinks[0],
            decalLinks[1],
            decalLinks[2],
            {"data.outputs.0.constant", R"({"R": 1, "G": 0, "B": 0, "A": 1})"}};
        Attempt linkedDecal(allocator);
        Run(env, allocator, golden, decalLinks, linkedDecal);
        material::MaterialTranslation linkedOut(allocator);
        REQUIRE(linkedDecal.error == ErrorCode::None &&
                TranslateAttempt(env, allocator, linkedDecal, linkedOut));
        CHECK(linkedOut.decalWrites == material::MaterialDecalWriteBaseColor);
        Attempt constantDecal(allocator);
        Run(env, allocator, golden, decalConstants, constantDecal);
        material::MaterialTranslation constantOut(allocator);
        REQUIRE(constantDecal.error == ErrorCode::None &&
                TranslateAttempt(env, allocator, constantDecal, constantOut));
        CHECK(constantOut.decalWrites == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// golden의 번역 결과는 UX11 전 모양(SurfaceFromShadingModel)과 같다. 값을 받는 핀의 테이블 판정은
// 머티리얼 쪽 valueEditable과 같다.
TEST(UnrealExchange_MaterialGraphOutputsMatchPreset) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        // 연결 없는 칸의 기본값까지 같아야 하므로 식을 끝까지 견준다. TwoSidedFoliage는
        // SubsurfaceColor 기본값이 다른 shading model이다(UE — 검정).
        for (const StringView model :
             {StringView(R"("MSM_DefaultLit")"), StringView(R"("MSM_TwoSidedFoliage")"),
              StringView(R"("MSM_ClearCoat")"), StringView(R"("MSM_Unlit")")}) {
            const JsonEdit edits[] = {{"settings.ShadingModel", model},
                                      {"data.outputs.7.from", FromConstant3},
                                      {"data.outputs.0.from", "null"},
                                      {"data.outputs.0.mask", "null"},
                                      {"data.outputs.3.from", "null"}};
            constexpr usize SharedEditCount = 2;
            const Span<const JsonEdit> all(edits, sizeof(edits) / sizeof(edits[0]));
            const Span<const JsonEdit> shared(edits, SharedEditCount);
            // Unlit의 BaseColor·Roughness 핀은 비활성이라 이어도 기본값이다(UE Material.cpp:
            // 7992–7999). 옛 모양은 연결을 썼으므로 golden이 이은 두 칸을 끊은 것과 견준다.
            const bool unlit = model == StringView(R"("MSM_Unlit")");
            Attempt pins(allocator);
            Attempt preset(allocator);
            Run(env, allocator, golden, shared, pins);
            Run(env, allocator, golden, unlit ? all : shared, preset);
            REQUIRE(pins.error == ErrorCode::None && preset.error == ErrorCode::None);
            REQUIRE(MakePresetShape(env, allocator, preset));
            material::MaterialTranslation fromPins(allocator);
            material::MaterialTranslation fromPreset(allocator);
            REQUIRE(TranslateAttempt(env, allocator, pins, fromPins) &&
                    TranslateAttempt(env, allocator, preset, fromPreset));
            CHECK(fromPins.shadingModels == fromPreset.shadingModels);
            const auto left = fromPins.module.Results();
            const auto right = fromPreset.module.Results();
            // subsurface 모델의 Opacity 핀은 고전 갈래에서만 활성이다(UE Material.cpp:8012–8081).
            // 불투명이면 Surface를 거친 쪽에는 그 결과가 없다.
            const bool opacityPin = model == StringView(R"("MSM_TwoSidedFoliage")");
            CHECK(left.Size() == right.Size() + (opacityPin ? 1 : 0));
            usize opacities = 0;
            for (const auto& actual : left) {
                opacities += actual.entry == material::IrEntry::Opacity ? 1 : 0;
            }

            CHECK(opacities == (opacityPin ? 1 : 0));
            for (const auto& expected : right) {
                usize matched = 0;
                for (const auto& actual : left) {
                    if (actual.entry == expected.entry && actual.slot == expected.slot) {
                        matched +=
                            SameExpression(fromPins, actual.value, fromPreset, expected.value) ? 1
                                                                                               : 0;
                    }
                }

                if (matched != 1) {
                    printf("    %.*s: result entry %u slot %.*s differs\n",
                           static_cast<int>(model.ByteCount()), model.Data(),
                           static_cast<uint32>(expected.entry),
                           static_cast<int>(expected.slot.ByteCount()), expected.slot.Data());
                }

                CHECK(matched == 1);
            }
        }

        // 값을 받는 핀에만 상수가 남는다.
        for (const OutputLink& link : OutputLinks) {
            const auto pin = material::FindMaterialOutputPin(link.pin);
            REQUIRE(pin.HasValue());
            StringBuilder<64> path(allocator);
            REQUIRE(path.TryAppendFormat(
                "{}constant",
                link.path.SliceBytes(0, link.path.ByteCount() - StringView("from").ByteCount())));
            const JsonEdit edits[] = {{"settings.ShadingModel", R"("MSM_FromMaterialExpression")"},
                                      {path.View(), "7"}};
            Attempt attempt(allocator);
            Run(env, allocator, golden, edits, attempt);
            REQUIRE(attempt.error == ErrorCode::None);
            const bool stored = OutputValue(env, allocator, attempt, link.pin).componentCount != 0;
            CHECK(stored == material::MaterialOutputPinInfoOf(pin.Value()).valueEditable);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 번역 판정과 도달: 참조가 없는 컬렉션 노드·TODO 상태 노드가 닿으면 실패, 쓰지 않는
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
             {StringView(R"("MaterialExpressionCollectionParameter")"),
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
        CHECK(Rejected(unused, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                       GoldenNodeCount));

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

// 하위 그래프(UX4b1b4a): Composite 하나(핀 reroute → 경계 핀, key 충돌 "Pin 1_2"·"Pin 1_3", 이름
// 없는 핀 "Pin 2", null 칸 뺌, 안의 mask·곱셈·주석, Composite layout 부가 값, 경고 없음, 같은
// 입력은 같은 구조), 연결 없는 경계 입력의 UE 상수, 중첩 둘·통과·빈 Composite·제목, 구조
// 오류(그래프 사이 간선 둘·Reroute 아닌 핀 식·방향 반대·소속 대상·이름 형식·순환) →
// CorruptBundle, 하위 그래프 안 custom output 도달. 성공한 것은 스키마 진단을 통과한다.
TEST(UnrealExchange_MaterialGraphSubgraphs) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];

        const JsonEdit oneEdit[] = {{"data.nodes", OneComposite},
                                    {"data.outputs.0.from", R"({"node": "RO0", "output": 0})"},
                                    {"data.outputs.0.mask", "null"},
                                    {"data.outputs.3.from", "null"}};
        Attempt one(allocator);
        Run(env, allocator, golden, oneEdit, one);
        REQUIRE(one.error == ErrorCode::None);
        CHECK(one.document.graphs.Size() == 2);
        CHECK(CountWarnings(one, AssetDiagnosticCode::UntranslatedMaterialNode) == 0);
        const nodegraph::Graph* main = GraphOwnedBy(one, Guid{});
        const nodegraph::GraphNode* collapsed = NodeIn(env, main, "Graph.Collapsed");
        REQUIRE(collapsed != nullptr);
        const nodegraph::Graph* sub = GraphOwnedBy(one, collapsed->id);
        REQUIRE(sub != nullptr);
        CHECK(sub->role == nodegraph::GraphRole::Collapsed);
        CHECK(BoundaryKeys(env, sub->inputs, {"Pin 1", "Pin 2"}));
        CHECK(BoundaryKeys(env, sub->outputs, {"Pin 1_2"}));
        CHECK(CountIn(env, main, "Graph.Reroute") == 0 && CountIn(env, sub, "Graph.Reroute") == 0);
        CHECK(CountIn(env, main, "Material.Multiply") == 0);
        const nodegraph::GraphNode* constant = NodeIn(env, main, "Material.Constant3");
        const nodegraph::GraphNode* output = NodeIn(env, main, "Material.Output");
        CHECK(EdgeIn(env, main, constant, "Result", collapsed, "Pin 1"));
        CHECK(EdgeIn(env, main, collapsed, "Pin 1_2", output, "BaseColor"));
        const nodegraph::GraphNode* boundaryIn = NodeIn(env, sub, "Graph.Input");
        const nodegraph::GraphNode* boundaryOut = NodeIn(env, sub, "Graph.Output");
        const nodegraph::GraphNode* multiply = NodeIn(env, sub, "Material.Multiply");
        const nodegraph::GraphNode* mask = NodeIn(env, sub, "Material.ComponentMask");
        CHECK(EdgeIn(env, sub, boundaryIn, "Pin 1", mask, "Input"));
        CHECK(EdgeIn(env, sub, mask, "Result", multiply, "A"));
        // RI1은 빈 입력에서 끝나므로 B는 미연결이다(UE GetTracedInput).
        CHECK(!EdgeIn(env, sub, boundaryIn, "Pin 2", multiply, "B"));
        CHECK(EdgeIn(env, sub, multiply, "Result", boundaryOut, "Pin 1_2"));
        CHECK(sub->edges.Size() == 3 && main->edges.Size() == 2);
        const nodegraph::GraphLayout* subLayout = LayoutFor(one, sub);
        const nodegraph::GraphLayout* mainLayout = LayoutFor(one, main);
        REQUIRE(subLayout != nullptr && mainLayout != nullptr);
        CHECK(StringView(subLayout->title.View()) == "Tint");
        CHECK(subLayout->comments.Size() == 1 && mainLayout->comments.IsEmpty());
        CHECK(subLayout->nodes.Size() == sub->nodes.Size() &&
              mainLayout->nodes.Size() == main->nodes.Size());
        CHECK(SchemaClean(env, allocator, one));
        bool composite = false;
        for (const nodegraph::NodeLayout& placed : mainLayout->nodes) {
            composite = composite || (placed.node == collapsed->id && placed.collapsed &&
                                      StringView(placed.bubble.View()) == "tint");
        }

        CHECK(composite);
        Attempt again(allocator);
        Run(env, allocator, golden, oneEdit, again);
        CHECK(again.error == ErrorCode::None && SameStructure(one, again));

        const JsonEdit nestedEdit[] = {{"data.nodes", NestedComposites},
                                       {"data.outputs.0.from", R"({"node": "RO1", "output": 0})"},
                                       {"data.outputs.0.mask", "null"},
                                       {"data.outputs.3.from", "null"}};
        Attempt nested(allocator);
        Run(env, allocator, golden, nestedEdit, nested);
        REQUIRE(nested.error == ErrorCode::None);
        CHECK(nested.document.graphs.Size() == 4);
        const nodegraph::Graph* top = GraphOwnedBy(nested, Guid{});
        CHECK(CountIn(env, top, "Graph.Collapsed") == 2);
        const nodegraph::GraphNode* outer = nullptr;
        const nodegraph::GraphNode* empty = nullptr;
        for (usize at = 0; at < 2; ++at) {
            const nodegraph::GraphNode* node = NodeIn(env, top, "Graph.Collapsed", at);
            const nodegraph::Graph* owned =
                node != nullptr ? GraphOwnedBy(nested, node->id) : nullptr;
            REQUIRE(owned != nullptr);
            (owned->inputs.IsEmpty() ? empty : outer) = node;
        }

        REQUIRE(outer != nullptr && empty != nullptr);
        const nodegraph::Graph* outerGraph = GraphOwnedBy(nested, outer->id);
        const nodegraph::GraphNode* inner = NodeIn(env, outerGraph, "Graph.Collapsed");
        REQUIRE(inner != nullptr);
        const nodegraph::Graph* innerGraph = GraphOwnedBy(nested, inner->id);
        const nodegraph::Graph* emptyGraph = GraphOwnedBy(nested, empty->id);
        REQUIRE(innerGraph != nullptr && emptyGraph != nullptr);
        CHECK(EdgeIn(env, top, NodeIn(env, top, "Material.Constant3"), "Result", outer, "In"));
        CHECK(EdgeIn(env, top, outer, "Out", NodeIn(env, top, "Material.Output"), "BaseColor"));
        CHECK(EdgeIn(env, outerGraph, NodeIn(env, outerGraph, "Graph.Input"), "In", inner, "A"));
        CHECK(EdgeIn(env, outerGraph, inner, "B", NodeIn(env, outerGraph, "Graph.Output"), "Out"));
        CHECK(EdgeIn(env, innerGraph, NodeIn(env, innerGraph, "Graph.Input"), "A",
                     NodeIn(env, innerGraph, "Graph.Output"), "B"));
        CHECK(emptyGraph->nodes.Size() == 2 && emptyGraph->outputs.IsEmpty() &&
              emptyGraph->edges.IsEmpty());
        CHECK(SchemaClean(env, allocator, nested));
        const nodegraph::GraphLayout* outerLayout = LayoutFor(nested, outerGraph);
        const nodegraph::GraphLayout* innerLayout = LayoutFor(nested, innerGraph);
        REQUIRE(outerLayout != nullptr && innerLayout != nullptr);
        CHECK(StringView(outerLayout->title.View()) == "Outer" &&
              StringView(innerLayout->title.View()) == "Inner");
        CHECK(outerLayout->nodes.Size() == outerGraph->nodes.Size() &&
              innerLayout->nodes.Size() == innerGraph->nodes.Size());

        // OneComposite 변형: (바꿀 곳, 바꿀 값, 진단, 오류, detail).
        struct Case {
            StringView from;
            StringView to;
            AssetDiagnosticCode code;
            ErrorCode error;
            uint64 detail;
        };

        constexpr StringView MultiplyA =
            R"({"name": "A", "from": {"node": "RI0", "output": 0}, "mask": [1, 0, 0, 0]})";
        const Case cases[] = {
            // 그래프 사이 간선(안의 X0가 바깥 K0를 바로 받음) — 받는 노드 X0.
            {MultiplyA, R"({"name": "A", "from": {"node": "K0", "output": 0}, "mask": null})",
             AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, OneMultiply},
            // mask를 끼운 그래프 사이 간선 — 받는 쪽이 임포터 노드라 내는 노드 K0.
            {MultiplyA,
             R"({"name": "A", "from": {"node": "K0", "output": 0}, "mask": [1, 0, 0, 0]})",
             AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, OneK0},
            // Reroute 아닌 핀 식 — PinBase PI.
            {R"("Expression": {"subobject": "M_Golden:RI0"})",
             R"("Expression": {"subobject": "M_Golden:X0"})", AssetDiagnosticCode::CorruptBundle,
             ErrorCode::CorruptData, OnePinBase},
            // 방향이 반대인 입력 PinBase — Composite C0.
            {R"("PinDirection": "EGPD_Output")", R"("PinDirection": "EGPD_Input")",
             AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, OneC0},
            // Composite가 아닌 노드를 가리키는 소속 — 주석 N0.
            {R"("SizeY": 50, "SubgraphExpression": {"subobject": "M_Golden:C0"})",
             R"("SizeY": 50, "SubgraphExpression": {"subobject": "M_Golden:K0"})",
             AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, OneComment},
            // 이름이 문자열이 아닌 경계 핀 — PinBase PI.
            {R"({"Name": "None", "Expression")", R"({"Name": 5, "Expression")",
             AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, OnePinBase},
            // 하위 그래프 안의 custom output도 도달 뿌리다(번역 못 한 노드가 닿음).
            {R"("M_Golden:C0"}}}])",
             R"("M_Golden:C0"}}}, {"name": "Q0", "class": "MaterialExpressionBogusOutput",)"
             R"( "position": [0, 0], "inputs": [], "outputs": [], "properties":)"
             R"( {"SubgraphExpression": {"subobject": "M_Golden:C0"}}}])",
             AssetDiagnosticCode::UntranslatedMaterialNode, ErrorCode::Unsupported, 1}};
        for (const Case& item : cases) {
            String nodes(allocator);
            REQUIRE(Variant(OneComposite, item.from, item.to, nodes));
            const JsonEdit edit[] = {{"data.nodes", nodes.View()},
                                     {"data.outputs.0.from", R"({"node": "RO0", "output": 0})"},
                                     {"data.outputs.0.mask", "null"},
                                     {"data.outputs.3.from", "null"}};
            Attempt attempt(allocator);
            Run(env, allocator, golden, edit, attempt);
            CHECK(Rejected(attempt, item.code, item.error, item.detail));
        }

        // 연결 없는 경계 입력: X0의 UE 상수 ConstB가 B 기본값이다(빈 reroute 사슬은 미연결).
        String constB(allocator);
        REQUIRE(Variant(OneComposite, R"("M_Golden:C0"}}}, {"name": "N0")",
                        R"("M_Golden:C0"}, "ConstB": 3}}, {"name": "N0")", constB));
        const JsonEdit constEdit[] = {{"data.nodes", constB.View()},
                                      {"data.outputs.0.from", R"({"node": "RO0", "output": 0})"},
                                      {"data.outputs.0.mask", "null"},
                                      {"data.outputs.3.from", "null"}};
        Attempt withConst(allocator);
        Run(env, allocator, golden, constEdit, withConst);
        REQUIRE(withConst.error == ErrorCode::None);
        const nodegraph::GraphNode* folded =
            NodeIn(env, GraphOwnedBy(withConst, Guid{}), "Graph.Collapsed");
        REQUIRE(folded != nullptr);
        const nodegraph::GraphNode* product =
            NodeIn(env, GraphOwnedBy(withConst, folded->id), "Material.Multiply");
        REQUIRE(product != nullptr && product->inputDefaults.Size() == 1);
        auto valueLease = env.types.AcquireValueType(
            GeneratedType<material::MaterialPinValue>::Id(), TypeKind::Struct);
        REQUIRE(valueLease);
        material::MaterialPinValue pinValue;
        REQUIRE(LoadStructRecord(allocator, env.objects, env.access,
                                 product->inputDefaults[0].value.bytes.View(), valueLease.Value(),
                                 &pinValue));
        CHECK(pinValue.x == 3.0f);

        // 덧붙임 충돌: 입력에 이미 "Pin 1_2"가 있으면 출력 "Pin 1"은 "Pin 1_3"이다.
        String suffix(allocator);
        REQUIRE(Variant(OneComposite, R"({"Name": "None", "Expression")",
                        R"({"Name": "Pin 1_2", "Expression")", suffix));
        const JsonEdit suffixEdit[] = {{"data.nodes", suffix.View()},
                                       {"data.outputs.0.from", R"({"node": "RO0", "output": 0})"},
                                       {"data.outputs.0.mask", "null"},
                                       {"data.outputs.3.from", "null"}};
        Attempt suffixed(allocator);
        Run(env, allocator, golden, suffixEdit, suffixed);
        REQUIRE(suffixed.error == ErrorCode::None);
        const nodegraph::GraphNode* suffixedNode =
            NodeIn(env, GraphOwnedBy(suffixed, Guid{}), "Graph.Collapsed");
        REQUIRE(suffixedNode != nullptr);
        const nodegraph::Graph* suffixedGraph = GraphOwnedBy(suffixed, suffixedNode->id);
        REQUIRE(suffixedGraph != nullptr);
        CHECK(BoundaryKeys(env, suffixedGraph->inputs, {"Pin 1", "Pin 1_2"}));
        CHECK(BoundaryKeys(env, suffixedGraph->outputs, {"Pin 1_3"}));

        // 소속 순환(C1이 안쪽 C2에 속함) — Composite C1.
        String cycle(allocator);
        REQUIRE(Variant(NestedComposites, R"("OutputExpressions": {"subobject": "M_Golden:PO1"}})",
                        R"("OutputExpressions": {"subobject": "M_Golden:PO1"},)"
                        R"( "SubgraphExpression": {"subobject": "M_Golden:C2"}})",
                        cycle));
        const JsonEdit cycleEdit[] = {{"data.nodes", cycle.View()},
                                      {"data.outputs.0.from", R"({"node": "RO1", "output": 0})"},
                                      {"data.outputs.0.mask", "null"},
                                      {"data.outputs.3.from", "null"}};
        Attempt cyclic(allocator);
        Run(env, allocator, golden, cycleEdit, cyclic);
        CHECK(Rejected(cyclic, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                       NestedOuter));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 함수 그래프(UX4b1b3a 3): 엔진 함수 사본이 domain MaterialFunction으로 번역되고(입출력·mask,
// 경고 없음), InputType 표, 일반 용도 파라미터 shared, 닿는 번역 못 한 노드는 실패, 닿지 않으면
// 빠진다.
TEST(UnrealExchange_MaterialGraphFunction) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Functions.rxbundle", bundle));
        const ExchangeAsset& function = bundle.Assets()[FindAsset(bundle, FunctionPath)];

        Attempt plain(allocator);
        RunWith(env, allocator, function, {}, plain, nullptr, true, true);
        REQUIRE(plain.error == ErrorCode::None);
        auto domain = env.names.TryFind("MaterialFunction");
        CHECK(domain && plain.document.domain == domain.Value());
        CHECK(CountType(env, plain, "Material.FunctionInput") == 1);
        CHECK(CountType(env, plain, "Material.FunctionOutput") == 2);
        CHECK(CountType(env, plain, "Material.ComponentMask") == 2);
        CHECK(CountType(env, plain, "Material.Output") == 0);
        CHECK(Main(plain).edges.Size() == 4);
        CHECK(plain.warnings.IsEmpty());
        CHECK(SchemaClean(env, allocator, plain));

        // InputType: 이름이 다른 값은 표로(경고 없음), 모르는 값은 경고 뒤 기본값이다.
        for (StringView value : {StringView(R"("FunctionInput_VolumeTexture")"),
                                 StringView(R"("FunctionInput_Substrate")"),
                                 StringView(R"("FunctionInput_Scalar")")}) {
            const JsonEdit volume[] = {{"data.nodes.1.properties.InputType", value}};
            Attempt mapped(allocator);
            RunWith(env, allocator, function, volume, mapped, nullptr, true, true);
            CHECK(mapped.error == ErrorCode::None && mapped.warnings.IsEmpty());
        }
        const JsonEdit unknown[] = {
            {"data.nodes.1.properties.InputType", R"("FunctionInput_Nope")"}};
        Attempt rejected(allocator);
        RunWith(env, allocator, function, unknown, rejected, nullptr, true, true);
        CHECK(rejected.error == ErrorCode::None &&
              CountWarningKey(rejected, AssetDiagnosticCode::UnsupportedSetting, "InputType") == 1);

        // 파라미터 shared: 일반 용도는 참, 레이어 용도는 거짓이다(맞춤은 함수 그래프 안에서).
        const JsonEdit parameter[] = {
            {"data.nodes.+",
             R"({"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
             R"("ParameterName": "Tint", "DefaultValue": 0.5, "ExpressionGUID": {"A": 9, "B": 0,)"
             R"( "C": 0, "D": 0}}})"}};
        for (bool shared : {true, false}) {
            Attempt attempt(allocator);
            RunWith(env, allocator, function, parameter, attempt, nullptr, true, shared);
            REQUIRE(attempt.error == ErrorCode::None);
            const nodegraph::GraphNode* node = FindType(env, attempt, "Material.ScalarParameter");
            REQUIRE(node != nullptr);
            material::ScalarParameterProperties properties;
            REQUIRE(LoadScalar(env, allocator, *node, properties));
            CHECK(properties.shared == shared);
        }

        // 닿는 번역 못 한 노드는 구조 도달로 실패, 닿지 않으면 빠진다.
        const JsonEdit reached[] = {
            {"data.nodes.2.class", R"("MaterialExpressionRuntimeVirtualTextureSample")"}};
        Attempt failed(allocator);
        RunWith(env, allocator, function, reached, failed, nullptr, true, true);
        CHECK(Rejected(failed, AssetDiagnosticCode::UntranslatedMaterialNode,
                       ErrorCode::Unsupported, 1));
        const JsonEdit unreached[] = {
            {"data.nodes.+",
             R"({"name": "V0", "class": "MaterialExpressionRuntimeVirtualTextureSample",)"
             R"( "position": [0, 0], "inputs": [], "outputs": [{"name": "", "mask": null}],)"
             R"( "properties": {}})"}};
        Attempt dropped(allocator);
        RunWith(env, allocator, function, unreached, dropped, nullptr, true, true);
        CHECK(dropped.error == ErrorCode::None &&
              CountWarnings(dropped, AssetDiagnosticCode::UntranslatedMaterialNode) == 1 &&
              Main(dropped).nodes.Size() == Main(plain).nodes.Size());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 함수 호출·컬렉션 노드(UX4b1b3a 1·2): 참조가 있으면 번역(번호 핀 P_<id>), 없으면 번역 못 한
// 노드 + MissingUnrealDependency, 덤프 모양 오류는 CorruptBundle, 서로 다른 컬렉션 셋은 실패다.
TEST(UnrealExchange_MaterialGraphFunctionCalls) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Functions.rxbundle", bundle));
        const ExchangeAsset& user = bundle.Assets()[FindAsset(bundle, FunctionUserPath)];
        OrderedMap<String, AssetId> references(allocator);
        const StringView paths[] = {FunctionPath, CollectionPath, "/Game/X/MPC_A.MPC_A",
                                    "/Game/X/MPC_B.MPC_B"};
        for (usize index = 0; index < 4; ++index) {
            String path(allocator);
            REQUIRE(path.TryAssign(paths[index]) &&
                    references.Insert(Move(path), AssetId{Guid{0xF0ull, index + 1}}));
        }

        Attempt linked(allocator);
        RunWith(env, allocator, user, {}, linked, &references, false, false);
        REQUIRE(linked.error == ErrorCode::None);
        CHECK(linked.warnings.IsEmpty());
        const nodegraph::GraphNode* call = FindType(env, linked, "Material.FunctionCall");
        CHECK(CountType(env, linked, "Material.ParameterCollectionValue") == 1);
        CHECK(HasEdgeInto(env, linked, call, CallInputPin));
        bool fromCall = false;
        auto outputPin = env.names.TryFind(CallOutputPin);
        for (const nodegraph::GraphEdge& edge : Main(linked).edges) {
            fromCall = fromCall || (call != nullptr && edge.fromNode == call->id && outputPin &&
                                    edge.fromPin == outputPin.Value());
        }

        CHECK(fromCall);
        CHECK(SchemaClean(env, allocator, linked));

        // 호출 입력에서 거꾸로 닿는 번역 못 한 노드는 닿음이다(판정 번역이 호출 입력을 보지
        // 않는다).
        const JsonEdit callInput[] = {
            {"data.nodes.0.class", R"("MaterialExpressionRuntimeVirtualTextureSample")"}};
        Attempt upstream(allocator);
        RunWith(env, allocator, user, callInput, upstream, &references, false, false);
        CHECK(Rejected(upstream, AssetDiagnosticCode::UntranslatedMaterialNode,
                       ErrorCode::Unsupported, 1));

        // CollectionTransform도 컬렉션 노드다.
        const JsonEdit transform[] = {
            {"data.nodes.2.class", R"("MaterialExpressionCollectionTransform")"}};
        Attempt transformed(allocator);
        RunWith(env, allocator, user, transform, transformed, &references, false, false);
        CHECK(transformed.error == ErrorCode::None &&
              CountType(env, transformed, "Material.ParameterCollectionTransform") == 1);

        // 참조가 없는 호출이 닿지 않으면 경고 뒤 빠진다.
        OrderedMap<String, AssetId> collectionOnly(allocator);
        {
            String path(allocator);
            REQUIRE(path.TryAssign(CollectionPath) &&
                    collectionOnly.Insert(Move(path), AssetId{Guid{0xF0ull, 2}}));
        }

        const JsonEdit unlinked[] = {{"data.outputs.0.from", "null"}};
        Attempt dropped(allocator);
        RunWith(env, allocator, user, unlinked, dropped, &collectionOnly, false, false);
        CHECK(dropped.error == ErrorCode::None &&
              CountType(env, dropped, "Material.FunctionCall") == 0 &&
              CountWarnings(dropped, AssetDiagnosticCode::MissingUnrealDependency) == 1);

        // 참조가 없으면 둘 다 번역 못 한 노드(닿음 — 실패)이고 의존 경고가 남는다.
        Attempt missing(allocator);
        RunWith(env, allocator, user, {}, missing, nullptr, false, false);
        CHECK(Rejected(missing, AssetDiagnosticCode::UntranslatedMaterialNode,
                       ErrorCode::Unsupported, 2));
        CHECK(CountWarnings(missing, AssetDiagnosticCode::MissingUnrealDependency) == 2);

        // 덤프 모양 오류: 약자 없는 이름, 모르는 약자, FunctionInputs 수 불일치.
        const JsonEdit plainName[] = {{"data.nodes.1.inputs.0.name", R"("Float2")"}};
        const JsonEdit badType[] = {{"data.nodes.1.inputs.0.name", R"j("Float2 (Q)")j"}};
        const JsonEdit extra[] = {{"data.nodes.1.properties.FunctionInputs.+",
                                   R"({"ExpressionInputId": {"A": 1, "B": 2, "C": 3, "D": 4}})"}};
        const JsonEdit outputCount[] = {
            {"data.nodes.1.properties.FunctionOutputs.+",
             R"({"ExpressionOutputId": {"A": 1, "B": 2, "C": 3, "D": 4},)"
             R"( "Output": {"OutputName": "X"}})"}};
        const JsonEdit brokenReference[] = {
            {"data.nodes.1.properties.MaterialFunction", R"("MF_BreakOut")"}};
        for (Span<const JsonEdit> edits :
             {Span<const JsonEdit>(plainName), Span<const JsonEdit>(badType),
              Span<const JsonEdit>(extra), Span<const JsonEdit>(outputCount),
              Span<const JsonEdit>(brokenReference)}) {
            Attempt corrupt(allocator);
            RunWith(env, allocator, user, edits, corrupt, &references, false, false);
            CHECK(Rejected(corrupt, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                           CallNodeIndex));
        }

        // 닿는 컬렉션 노드의 서로 다른 컬렉션이 셋이면 실패(detail = 세 번째를 처음 쓴 노드).
        constexpr StringView TwoCollections =
            R"({"name": "C1", "class": "MaterialExpressionCollectionParameter", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"Collection":)"
            R"( {"objectPath": "/Game/X/MPC_A.MPC_A"}, "ParameterName": "P", "ParameterId": {"A": 1,)"
            R"( "B": 0, "C": 0, "D": 0}}})";
        constexpr StringView ThirdCollection =
            R"({"name": "C2", "class": "MaterialExpressionCollectionParameter", "position": [0, 0],)"
            R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {"Collection":)"
            R"( {"objectPath": "/Game/X/MPC_B.MPC_B"}, "ParameterName": "P", "ParameterId": {"A": 2,)"
            R"( "B": 0, "C": 0, "D": 0}}})";
        const JsonEdit three[] = {{"data.nodes.+", TwoCollections},
                                  {"data.nodes.+", ThirdCollection},
                                  {"data.outputs.1.from", R"({"node": "C1", "output": 0})"},
                                  {"data.outputs.2.from", R"({"node": "C2", "output": 0})"}};
        Attempt limited(allocator);
        RunWith(env, allocator, user, three, limited, &references, false, false);
        CHECK(
            Rejected(limited, AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported, 4));
        // 닿지 않는 세 번째 컬렉션은 세지 않는다.
        const JsonEdit unreached[] = {{"data.nodes.+", TwoCollections},
                                      {"data.nodes.+", ThirdCollection},
                                      {"data.outputs.1.from", R"({"node": "C1", "output": 0})"}};
        Attempt counted(allocator);
        RunWith(env, allocator, user, unreached, counted, &references, false, false);
        CHECK(counted.error == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 함수 쪽 값 맞춤(UX4b1b3b2 2): 그룹 첫 노드보다 앞선 호출의 함수 공유 파라미터가 UE 첫 값이라
// 머티리얼 노드 기본값이 그 값이 되고, 첫 값과 다른 함수 쪽 값은 ParameterDefaultConflict(detail =
// 호출 노드 번호)다. 머티리얼 노드가 앞서면 그 값 그대로이고, 종류가 다르면 상관없다.
TEST(UnrealExchange_MaterialGraphFunctionValues) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Functions.rxbundle", bundle));
        const ExchangeAsset& user = bundle.Assets()[FindAsset(bundle, FunctionUserPath)];
        OrderedMap<String, AssetId> references(allocator);
        const StringView paths[] = {FunctionPath, CollectionPath};
        for (usize index = 0; index < 2; ++index) {
            String path(allocator);
            REQUIRE(path.TryAssign(paths[index]) &&
                    references.Insert(Move(path), AssetId{Guid{0xF0ull, index + 1}}));
        }

        // 머티리얼 Tint(0.7)는 node 3이다(호출 node 1 뒤).
        const JsonEdit tint[] = {
            {"data.nodes.+",
             R"({"name": "S0", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
             R"("ParameterName": "Tint", "DefaultValue": 0.7, "ExpressionGUID": {"A": 9, "B": 0,)"
             R"( "C": 0, "D": 0}}})"}};
        const auto parameter = [&](usize call, material::MaterialParameterType type,
                                   double value) noexcept {
            ExchangeFunctionParameter item(allocator);
            item.callNode = call;
            item.type = type;
            item.defaults[0] = value;
            (void)item.name.TryAssign("tint");
            return item;
        };

        const auto tintValue = [&](const Attempt& attempt) noexcept {
            const nodegraph::GraphNode* node = FindType(env, attempt, "Material.ScalarParameter");
            material::ScalarParameterProperties properties;
            return node != nullptr && LoadScalar(env, allocator, *node, properties)
                       ? properties.defaultValue
                       : -1.0f;
        };

        // 호출이 앞서면 함수 값(0.25)이 첫 값이고, 다른 함수 값(0.5)과 값이 바뀐 첫 노드(0.7)가
        // 경고다.
        Array<ExchangeFunctionParameter> before(allocator);
        REQUIRE(before.TryPushBack(parameter(1, material::MaterialParameterType::Scalar, 0.25)));
        REQUIRE(before.TryPushBack(parameter(1, material::MaterialParameterType::Scalar, 0.5)));
        Attempt adopted(allocator);
        RunWith(env, allocator, user, tint, adopted, &references, false, false, before.View());
        REQUIRE(adopted.error == ErrorCode::None);
        CHECK(tintValue(adopted) == 0.25f);
        CHECK(CountWarningKey(adopted, AssetDiagnosticCode::ParameterDefaultConflict, "Tint") == 2);

        // 머티리얼 노드가 앞서면(호출 node 5) 그 값 그대로이고 다른 함수 값은 경고다.
        Array<ExchangeFunctionParameter> after(allocator);
        REQUIRE(after.TryPushBack(parameter(5, material::MaterialParameterType::Scalar, 0.25)));
        Attempt kept(allocator);
        RunWith(env, allocator, user, tint, kept, &references, false, false, after.View());
        REQUIRE(kept.error == ErrorCode::None);
        CHECK(tintValue(kept) == 0.7f);
        CHECK(CountWarnings(kept, AssetDiagnosticCode::ParameterDefaultConflict) == 1);

        // 같은 값·다른 종류는 경고가 없다.
        Array<ExchangeFunctionParameter> quiet(allocator);
        REQUIRE(quiet.TryPushBack(parameter(5, material::MaterialParameterType::Scalar, 0.7)));
        REQUIRE(quiet.TryPushBack(parameter(1, material::MaterialParameterType::Vector, 0.1)));
        Attempt same(allocator);
        RunWith(env, allocator, user, tint, same, &references, false, false, quiet.View());
        REQUIRE(same.error == ErrorCode::None);
        CHECK(tintValue(same) == 0.7f);
        CHECK(CountWarnings(same, AssetDiagnosticCode::ParameterDefaultConflict) == 0);

        // 그룹 멤버는 첫 값(함수 0.25)과 비교한다: 0.25 멤버는 경고 없음, 바뀐 첫 노드(0.7)는 경고.
        JsonEdit grouped[] = {
            tint[0],
            {"data.nodes.+",
             R"({"name": "S1", "class": "MaterialExpressionScalarParameter", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
             R"("ParameterName": "TINT", "DefaultValue": 0.25, "ExpressionGUID": {"A": 10,)"
             R"( "B": 0, "C": 0, "D": 0}}})"}};
        Array<ExchangeFunctionParameter> single(allocator);
        REQUIRE(single.TryPushBack(parameter(1, material::MaterialParameterType::Scalar, 0.25)));
        Attempt members(allocator);
        RunWith(env, allocator, user, grouped, members, &references, false, false, single.View());
        REQUIRE(members.error == ErrorCode::None);
        CHECK(CountWarnings(members, AssetDiagnosticCode::ParameterDefaultConflict) == 1);
        bool leaderWarned = false;
        for (const ExchangeSettingWarning& warning : members.warnings) {
            leaderWarned =
                leaderWarned || (warning.code == AssetDiagnosticCode::ParameterDefaultConflict &&
                                 warning.detail == 3);
        }

        CHECK(leaderWarned);

        // 머티리얼 그룹이 없는 함수 값끼리도 처음 값과 다르면 경고다.
        Array<ExchangeFunctionParameter> functionsOnly(allocator);
        REQUIRE(
            functionsOnly.TryPushBack(parameter(1, material::MaterialParameterType::Scalar, 0.1)));
        REQUIRE(
            functionsOnly.TryPushBack(parameter(1, material::MaterialParameterType::Scalar, 0.9)));
        Attempt lonely(allocator);
        RunWith(env, allocator, user, {}, lonely, &references, false, false, functionsOnly.View());
        REQUIRE(lonely.error == ErrorCode::None);
        CHECK(CountWarnings(lonely, AssetDiagnosticCode::ParameterDefaultConflict) == 1);

        // Vector 첫 값은 UE 색 모양으로 바꿔 넣는다.
        const JsonEdit color[] = {
            {"data.nodes.+",
             R"({"name": "V0", "class": "MaterialExpressionVectorParameter", "position": [0, 0],)"
             R"( "inputs": [], "outputs": [{"name": "RGB", "mask": [1, 1, 1, 0]}, {"name": "R",)"
             R"( "mask": [1, 0, 0, 0]}, {"name": "G", "mask": [0, 1, 0, 0]}, {"name": "B", "mask":)"
             R"( [0, 0, 1, 0]}, {"name": "A", "mask": [0, 0, 0, 1]}, {"name": "RGBA", "mask":)"
             R"( [1, 1, 1, 1]}], "properties": {"ParameterName": "Tint", "DefaultValue": {"R": 0,)"
             R"( "G": 0, "B": 0, "A": 1}, "ExpressionGUID": {"A": 11, "B": 0, "C": 0, "D": 0}}})"}};
        Array<ExchangeFunctionParameter> vector(allocator);
        ExchangeFunctionParameter red = parameter(1, material::MaterialParameterType::Vector, 1.0);
        red.defaults[3] = 1.0;
        REQUIRE(vector.TryPushBack(Move(red)));
        Attempt colored(allocator);
        RunWith(env, allocator, user, color, colored, &references, false, false, vector.View());
        REQUIRE(colored.error == ErrorCode::None);
        CHECK(CountWarnings(colored, AssetDiagnosticCode::ParameterDefaultConflict) == 1);
        CHECK(CountWarnings(colored, AssetDiagnosticCode::UnsupportedSetting) == 0);

        // 함수 기본 텍스처를 되돌릴 수 없으면 머티리얼 값을 두고 의존 경고다.
        const JsonEdit texture[] = {
            {"data.nodes.+",
             R"({"name": "T0", "class": "MaterialExpressionTextureObjectParameter", "position":)"
             R"( [0, 0], "inputs": [], "outputs": [{"name": "", "mask": null}], "properties": {)"
             R"("ParameterName": "Tint", "Texture": null, "ExpressionGUID": {"A": 12, "B": 0,)"
             R"( "C": 0, "D": 0}}})"}};
        Array<ExchangeFunctionParameter> textures(allocator);
        ExchangeFunctionParameter far = parameter(1, material::MaterialParameterType::Texture, 0.0);
        far.asset = AssetId{Guid{0xABCull, 1}};
        REQUIRE(textures.TryPushBack(Move(far)));
        Attempt unresolved(allocator);
        RunWith(env, allocator, user, texture, unresolved, &references, false, false,
                textures.View());
        REQUIRE(unresolved.error == ErrorCode::None);
        CHECK(CountWarnings(unresolved, AssetDiagnosticCode::MissingUnrealDependency) == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 결과 3번 그래프(8.9절 10번 UX6b1 3): 엔진 기본 머티리얼 MaterialSample → Output.Surface 하나이고
// 스키마 진단을 통과한다.
TEST(UnrealExchange_MaterialGraphDefault) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        Attempt attempt(allocator);
        attempt.prepared = Edit(allocator, golden, {}, {}, attempt.edited);
        REQUIRE(attempt.prepared);
        ExchangeMaterialGraphInput input;
        input.asset = &attempt.edited.asset;
        input.traits = &attempt.traits;
        input.nodeTypes = &env.registry;
        input.catalog = &env.nodes;
        input.registry = &env.objects;
        input.access = env.access;
        input.allocator = &allocator;
        auto built = TranslateExchangeDefaultMaterialGraph(input, EngineDefaultSurfaceMaterialId,
                                                           attempt.document, attempt.layout,
                                                           attempt.failure);
        REQUIRE(built);
        CHECK(Main(attempt).nodes.Size() == 2 && Main(attempt).edges.Size() == 1);
        CHECK(CountType(env, attempt, "Material.MaterialSample") == 1);
        CHECK(SchemaClean(env, allocator, attempt));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 결과 2번 그래프(8.9절 10번 UX6b2 3): 텍스처 파라미터 9개(고정 parameterId·V10 samplerType·보조
// 텍스처 기본값)·표면·출력, 연결 11개(표면 7·출력 3 — Opacity는 둘 다·표면 → 출력 1), 스키마 진단
// 통과. 텍스처 수가 9가 아니거나 asset이 null이면 InvalidArgument다.
TEST(UnrealExchange_MaterialGraphBaked) {
    SystemAllocator allocator;
    {
        GraphEnv env(allocator);
        REQUIRE(env.ready);
        ExchangeBundle bundle(allocator);
        REQUIRE(OpenFixture(allocator, "Golden.rxbundle", bundle));
        const ExchangeAsset& golden = bundle.Assets()[FindAsset(bundle, GoldenMaterialPath)];
        Attempt attempt(allocator);
        attempt.prepared = Edit(allocator, golden, {}, {}, attempt.edited);
        REQUIRE(attempt.prepared);
        ExchangeMaterialGraphInput input;
        input.asset = &attempt.edited.asset;
        input.traits = &attempt.traits;
        input.nodeTypes = &env.registry;
        input.catalog = &env.nodes;
        input.registry = &env.objects;
        input.access = env.access;
        input.allocator = &allocator;
        ExchangeBakedTexture textures[ExchangeBakedPropertyCount];
        for (usize index = 0; index < ExchangeBakedPropertyCount; ++index) {
            textures[index].asset = AssetId{Guid{0x100ull + index, 0x200ull}};
            // BaseColor는 sRGB, Metallic도 sRGB로 두어 회색조 sRGB 분기를 본다.
            textures[index].srgb = index == 0 || index == 2;
        }

        auto built =
            TranslateExchangeBakedMaterialGraph(input, Span<const ExchangeBakedTexture>(textures),
                                                attempt.document, attempt.layout, attempt.failure);
        REQUIRE(built);
        CHECK(Main(attempt).nodes.Size() == ExchangeBakedPropertyCount + 2);
        CHECK(Main(attempt).edges.Size() == 11);
        CHECK(CountType(env, attempt, "Material.TextureSampleParameter2D") ==
              ExchangeBakedPropertyCount);
        CHECK(SchemaClean(env, allocator, attempt));
        auto lease = env.types.AcquireValueType(
            GeneratedType<material::TextureSampleParameter2DProperties>::Id(), TypeKind::Struct);
        REQUIRE(lease);
        usize checked = 0;
        for (const nodegraph::GraphNode& node : Main(attempt).nodes) {
            material::TextureSampleParameter2DProperties properties(allocator);
            if (!LoadStructRecord(allocator, env.objects, env.access, node.properties.bytes.View(),
                                  lease.Value(), &properties)) {
                continue;
            }

            for (usize index = 0; index < ExchangeBakedPropertyCount; ++index) {
                if (properties.parameterId != ExchangeBakedParameterId(index)) {
                    continue;
                }

                ++checked;
                CHECK(properties.texture.assetId == textures[index].asset);
                const material::SamplerType expected =
                    index == 0   ? material::SamplerType::Color
                    : index == 1 ? material::SamplerType::Normal
                    : index == 2 ? material::SamplerType::Grayscale
                    : index == 5 ? material::SamplerType::LinearColor
                                 : material::SamplerType::LinearGrayscale;
                CHECK(properties.samplerType == expected);
            }
        }

        CHECK(checked == ExchangeBakedPropertyCount);
        // 고정 id는 owner와 상관없고 속성마다 다르다.
        CHECK(ExchangeBakedParameterId(0) != ExchangeBakedParameterId(1) &&
              ExchangeBakedParameterId(ExchangeBakedPropertyCount) == Guid{});
        CHECK(ExchangeBakedCompression(1) == TextureCompressionSettings::Normalmap &&
              ExchangeBakedCompression(5) == TextureCompressionSettings::HDR &&
              ExchangeBakedCompression(0) == TextureCompressionSettings::Default &&
              ExchangeBakedCompression(8) == TextureCompressionSettings::Grayscale);

        Attempt shortList(allocator);
        CHECK(!TranslateExchangeBakedMaterialGraph(
            input, Span<const ExchangeBakedTexture>(textures, 3), shortList.document,
            shortList.layout, shortList.failure));
        CHECK(shortList.failure.code == AssetDiagnosticCode::InvalidSource);
        textures[4].asset = AssetId{};
        CHECK(!TranslateExchangeBakedMaterialGraph(
            input, Span<const ExchangeBakedTexture>(textures), shortList.document, shortList.layout,
            shortList.failure));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_material_graph_tests_file
