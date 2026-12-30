#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialGeneratedSource.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/Tests/MaterialFunctionFixture.h>
#include <MaterialCompiler/Tests/MaterialGraphFixture.h>
#include <MaterialCompiler/Tests/MaterialRegisteredEnv.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialUnrealClassEntry.h>
#include <RenderTraceMaterial/RenderTraceMaterialModule.h>
#include <RenderTraceMaterial/RenderTraceMaterialNodes.h>
#include <RenderTraceMaterial/RenderTracePhysicalMaterialInput.generated.h>
#include <RenderTraceMaterial/RenderTracePhysicalMaterialOutputProperties.generated.h>

// RenderTrace.PhysicalMaterialOutput 노드의 시험이다(Docs/Design/MaterialSystem 21.11절 1번): 핀의
// 순서와 이름, 순서를 옮긴 뒤의 연결, 재질 없음·연결 없음·17개·노드 둘의 오류, 함수 안의 노드,
// 등록하지 않은 환경, Unreal 클래스 테이블.
namespace rocks::render_trace_material_test {

using namespace rocks::material;
using namespace material_graph_fixture;
using namespace material_function_fixture;
using namespace material_node_test_support;

namespace {

constexpr StringView InputPinPrefix = "M_";
constexpr usize NoOpenInput = static_cast<usize>(-1);
constexpr Guid FunctionId{0x5254ull, 0x10};
constexpr Guid FunctionResultId{0x5254ull, 0x20};

// 노드와 그 속성 타입을 등록한 번역 환경이다.
struct RenderTraceEnv : RegisteredEnv {
    RenderTraceEnv() noexcept : RegisteredEnv(RenderTraceMaterialNodes()) {
        ready = ready && RegisterRenderTraceMaterialTypes(env.modules).IsOk();
    }
};

Guid InputId(usize index) noexcept {
    return Guid{0x5254494eull, index + 1};
}

Guid PhysicalId(usize index) noexcept {
    return Guid{0x5254504dull, index + 1};
}

// 입력마다 내는 값이다(접히는 상수).
float InputValue(usize index) noexcept {
    return static_cast<float>(index + 1);
}

StringView InputPinKey(TranslatorEnv& env, usize index) noexcept {
    auto key = MaterialGuidPinKey(env.names, InputPinPrefix, InputId(index));
    if (!key) {
        return StringView();
    }

    auto lease = env.names.Acquire(key.Value());
    return lease ? lease.Value().View() : StringView();
}

// 원소 번호 order의 순서로 담은 노드 속성이다. empty의 물리 재질은 비운다.
Array<uint8> SaveInputs(TranslatorEnv& env, Span<const usize> order,
                        usize empty = NoOpenInput) noexcept {
    RenderTracePhysicalMaterialOutputProperties properties(env.allocator);
    for (const usize index : order) {
        RenderTracePhysicalMaterialInput input;
        input.id = InputId(index);
        if (index != empty) {
            input.physicalMaterial.assetId = AssetId{PhysicalId(index)};
        }

        if (!properties.inputs.TryPushBack(input)) {
            return Array<uint8>(env.allocator);
        }
    }

    return env.Save(properties);
}

// 입력이 count개인 출력 노드다. open은 연결하지 않고 empty는 물리 재질을 비운다.
Guid AddOutput(GraphFixture& fixture, usize count, usize open = NoOpenInput,
               usize empty = NoOpenInput) noexcept {
    TranslatorEnv& env = fixture.env;
    Array<usize> order(env.allocator);
    for (usize index = 0; index < count; ++index) {
        fixture.ready = order.TryPushBack(index).IsOk() && fixture.ready;
    }

    const Guid node = fixture.Add(RenderTracePhysicalMaterialOutputNodeType,
                                  SaveInputs(env, order.View(), empty));
    for (usize index = 0; index < count; ++index) {
        if (index != open) {
            fixture.Connect(AddConstant(fixture, InputValue(index)), "Result", node,
                            InputPinKey(env, index));
        }
    }

    return node;
}

// 출력 번호 slot("RenderTracePhysicalMaterial0", …)의 첫 성분 상수다(없으면 −1).
float OutputConstant(const MaterialTranslation& out, StringView slot) noexcept {
    const IrResult* result = FindResult(out, slot);
    return result != nullptr && ValueOf(out, result->value).op == IrOp::Constant
               ? FloatOf(ValueOf(out, result->value), 0)
               : -1.0f;
}

} // namespace

// Unreal 클래스 테이블의 행과 짝이 맞는다. 등록을 놓으면 모르는 노드가 된다.
TEST(RenderTraceMaterial_MatchesUnrealClass) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    auto registered = RegisterMaterialNodes(RenderTraceMaterialNodes(), library);
    REQUIRE(registered);
    auto nodes = library.Current();
    REQUIRE(nodes);
    const MaterialNodeDefinition* definition =
        nodes.Value()->Find(RenderTracePhysicalMaterialOutputNodeType);
    REQUIRE(definition != nullptr);
    // 편집기가 이 접두로 핀의 원소를 찾아 물리 재질의 이름을 보인다. 핀의 키와 같아야 한다.
    REQUIRE(definition->pinElements.Size() == 1);
    CHECK(definition->pinElements[0].pinPrefix == InputPinPrefix);
    CHECK(definition->pinElements[0].assetField == StringView("physicalMaterial"));
    usize rows = 0;
    for (const MaterialUnrealClassEntry& entry : MaterialUnrealClassEntries()) {
        if (entry.node == RenderTracePhysicalMaterialOutputNodeType) {
            ++rows;
            CHECK(entry.status == MaterialUnrealClassStatus::Plugin);
        }
    }

    CHECK(rows == 1);
    registered.Value().Reset();
    auto remaining = library.Current();
    REQUIRE(remaining);
    CHECK(remaining.Value()->Find(RenderTracePhysicalMaterialOutputNodeType) == nullptr);
}

// 핀은 배열 순서의 float이고 이름은 1부터 세는 번호다. id가 0이거나 겹치면 핀을 만들지 않는다.
TEST(RenderTraceMaterial_Pins) {
    RenderTraceEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    const auto collect = [&](const Array<uint8>& bytes, nodegraph::PinList& pins) noexcept {
        GraphFixture fixture(env);
        const nodegraph::GraphNode* node =
            fixture.Find(fixture.Add(RenderTracePhysicalMaterialOutputNodeType, bytes));
        return fixture.ready && node != nullptr
                   ? env.registry.CollectPins(fixture.document, fixture.Main(), *node, pins)
                   : Result<void>::Failure(ErrorCode::NotFound);
    };
    const usize order[] = {1, 0};
    nodegraph::PinList pins(env.allocator);
    REQUIRE(collect(SaveInputs(env, order), pins));
    REQUIRE(pins.Size() == 2);
    const StringView names[] = {"Input 1", "Input 2"};
    for (usize at = 0; at < 2; ++at) {
        const nodegraph::PinDescriptor& pin = pins.View()[at];
        CHECK(pin.key == env.Intern(InputPinKey(env, order[at])));
        CHECK(pin.direction == nodegraph::PinDirection::Input);
        CHECK(pin.type == ToPinTypeId(MaterialPinType::Float1));
        CHECK(pin.valuePolicy == nodegraph::PinValuePolicy::Hidden);
        CHECK(pin.displayName == names[at]);
    }

    const usize repeated[] = {0, 0};
    nodegraph::PinList none(env.allocator);
    CHECK(collect(SaveInputs(env, repeated), none).Error() == ErrorCode::InvalidArgument);
    RenderTracePhysicalMaterialOutputProperties unnamed(env.allocator);
    REQUIRE(unnamed.inputs.TryPushBack(RenderTracePhysicalMaterialInput{}));
    nodegraph::PinList empty(env.allocator);
    CHECK(collect(env.Save(unnamed), empty).Error() == ErrorCode::InvalidArgument);
}

// 출력 번호와 물리 재질 목록은 배열 순서다. 순서를 옮겨도 연결은 자기 원소를 따라간다.
TEST(RenderTraceMaterial_OutputsFollowElements) {
    RenderTraceEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    GraphFixture fixture(env);
    const Guid node = AddOutput(fixture, 3);
    MaterialTranslation out(env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(out.diagnostics.items.IsEmpty());
    const StringView slots[] = {"RenderTracePhysicalMaterial0", "RenderTracePhysicalMaterial1",
                                "RenderTracePhysicalMaterial2"};
    const usize straight[] = {0, 1, 2};
    const usize moved[] = {2, 0, 1};
    const auto check = [&](Span<const usize> order) noexcept {
        REQUIRE(out.physicalMaterialOutputs.Size() == 3);
        for (usize at = 0; at < 3; ++at) {
            CHECK(OutputConstant(out, slots[at]) == InputValue(order[at]));
            CHECK(out.physicalMaterialOutputs[at] == PhysicalId(order[at]));
        }
    };
    check(straight);

    nodegraph::GraphNode* edited = fixture.Find(node);
    REQUIRE(edited != nullptr);
    edited->properties.bytes.Clear();
    REQUIRE(edited->properties.bytes.TryAppend(SaveInputs(env, moved).View()));
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    check(moved);

    // 셰이더에는 이 출력의 정의 이름만 있고 지형 출력의 이름은 없다.
    const MaterialTraitsDesc traits = Traits();
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(
        WriteMaterialSource(env.allocator, out.module, traits, TestAssetId, MainGraphId, source));
    CHECK(
        source.text.View().Contains("#define MATERIAL_CUSTOM_OUTPUT_RENDER_TRACE_PHYSICAL_MATERIAL "
                                    "3\n",
                                    StringComparison::CaseSensitive));
    CHECK(!source.text.View().Contains("MATERIAL_CUSTOM_OUTPUT_PHYSICAL_MATERIAL",
                                       StringComparison::CaseSensitive));
}

// 연결이 없거나 물리 재질이 빈 입력은 그 노드의 오류다.
TEST(RenderTraceMaterial_IncompleteInputs) {
    RenderTraceEnv scene;
    REQUIRE(scene.ready);
    GraphFixture open(scene.env);
    const Guid openNode = AddOutput(open, 2, 1);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(open, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, openNode));
    CHECK(HasMessage(out, "Input missing"));

    GraphFixture empty(scene.env);
    const Guid emptyNode = AddOutput(empty, 2, NoOpenInput, 0);
    REQUIRE(scene.Translate(empty, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, emptyNode));
    CHECK(HasMessage(out, "Physical material not set."));
}

// 입력은 16개까지다. 머티리얼에는 이 노드가 하나다.
TEST(RenderTraceMaterial_Limits) {
    RenderTraceEnv scene;
    REQUIRE(scene.ready);
    for (const usize count : {MaxPhysicalMaterialOutputs, MaxPhysicalMaterialOutputs + 1}) {
        GraphFixture fixture(scene.env);
        const Guid node = AddOutput(fixture, count);
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(scene.Translate(fixture, out));
        CHECK(out.succeeded == (count == MaxPhysicalMaterialOutputs));
        if (count > MaxPhysicalMaterialOutputs) {
            CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::BudgetExceeded, node));
        }
    }

    GraphFixture twice(scene.env);
    AddOutput(twice, 1);
    const Guid second = AddOutput(twice, 1);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(twice, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::UnsupportedCapability, second));
    CHECK(HasMessage(out, "The material can contain only one Physical Material Output node"));
}

// 함수 안의 노드도 그 함수를 부른 머티리얼의 출력이다.
TEST(RenderTraceMaterial_InsideFunction) {
    RenderTraceEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    FunctionFixture function(env, FunctionId, "Traced");
    AddOutput(function.graph, 2);
    function.graph.Connect(AddConstant(function.graph, 0.25f), "Result",
                           AddFunctionOutput(function.graph, FunctionResultId), "A");
    REQUIRE(function.graph.ready);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));

    GraphFixture fixture(env);
    const Guid results[] = {FunctionResultId};
    EmitEmissive(fixture, AddCall(fixture, FunctionId, {}, results), PinKey(env, FunctionResultId));
    REQUIRE(fixture.ready);
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input = scene.InputOf(fixture, traits);
    input.sources = &sources;
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateMaterial(env.allocator, input, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.physicalMaterialOutputs.Size() == 2);
    CHECK(OutputConstant(out, "RenderTracePhysicalMaterial1") == InputValue(1));
}

// 모듈을 올리지 않은 도구에서는 경고 하나와 함께 출력 없이 번역한다.
TEST(RenderTraceMaterial_UnregisteredWarns) {
    RenderTraceEnv registered;
    REQUIRE(registered.ready);
    const usize order[] = {0};
    const Array<uint8> bytes = SaveInputs(registered.env, order);
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid node = fixture.Add(RenderTracePhysicalMaterialOutputNodeType, bytes);
    fixture.Connect(AddConstant(fixture, InputValue(0)), "Result", node, InputPinKey(env, 0));
    REQUIRE(fixture.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    CHECK(out.succeeded);
    CHECK(out.physicalMaterialOutputs.IsEmpty());
    CHECK(CountDiagnostics(out, MaterialDiagnosticCode::UnknownNode,
                           nodegraph::GraphDiagnosticSeverity::Warning) == 1);
}

} // namespace rocks::render_trace_material_test
