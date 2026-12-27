#include <Base/InitializerList.h>

#include "MaterialFunctionFixture.h"

// MS2e2 시험이다(Docs/Design/MaterialSystem 6.12절 MS2e2): 함수 호출 펼치기(값 전달·입력 형 맞춤),
// FunctionInput 미리보기 기본값·필수 입력, 함수 출력 연결 없음, 호출 오류(참조 없음·에셋 없음·입력
// 색인·재귀·깊이 상한), 함수 안 진단 위치·접두, 쓰지 않는 출력은 번역하지 않음, 파라미터
// scope(MS-T9 반복 호출은 독립·shared는 하나, scope별 V8), MaterialSample, 의존 목록을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_functions_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

constexpr uint64 FunctionAssetHigh = 0x4d4146554e435431ull;
constexpr Guid FunctionAssetF{FunctionAssetHigh, 1};
constexpr Guid FunctionAssetG{FunctionAssetHigh, 2};
constexpr Guid SampleAssetM{FunctionAssetHigh, 3};
// 파라미터를 가진 MaterialSample 참조 머티리얼이다.
constexpr Guid SampleAssetN{FunctionAssetHigh, 4};
// 고전 핀만 이은 MaterialSample 참조 머티리얼이다(Surface 연결 없음).
constexpr Guid SampleAssetClassic{FunctionAssetHigh, 5};
constexpr Guid FunctionInputIdIn{0x4d41464e494e5054ull, 1};
constexpr Guid FunctionOutputIdOut{0x4d41464e4f555450ull, 1};
constexpr Guid FunctionOutputIdSecond{0x4d41464e4f555450ull, 2};
constexpr Guid FunctionParameterId{0x4d41464e50415241ull, 1};
// 깊이 상한 시험의 함수 수다(주 그래프 호출 깊이 1 — 마지막 호출이 상한 + 1).
constexpr usize FunctionChainLength = 65;

// 함수 F: In(Scalar) → Out(id FunctionOutputIdOut).
void BuildPassThrough(FunctionFixture& function, bool usePreview = false,
                      float preview = 0.0f) noexcept {
    const Guid input = AddFunctionInput(function.graph, FunctionInputIdIn,
                                        FunctionInputType::Scalar, usePreview, preview);
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
    function.graph.Connect(input, "Result", output, "A");
}

} // namespace

// 호출 쪽 값이 함수 입력 → 출력으로 지나가고, 읽은 함수가 의존 목록에 남는다.
TEST(MaterialFunctions_CallPassesValue) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAssetF, "F");
    BuildPassThrough(function);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid inputs[] = {FunctionInputIdIn};
    const Guid outputs[] = {FunctionOutputIdOut};
    const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
    main.Connect(AddConstant(main, 0.25f), "Result", call, PinKey(env, FunctionInputIdIn));
    EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
    REQUIRE(main.ready);
    REQUIRE(function.graph.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    CHECK(EmissiveConstant(out) == 0.25f);
    REQUIRE(out.dependencies.Size() == 1);
    CHECK(out.dependencies[0].role == MaterialDependencyRole::Function);
    CHECK(out.dependencies[0].asset == FunctionAssetF);
}

// 호출 쪽 연결이 없으면: usePreviewValueAsDefault면 previewValue·Preview 연결, 아니면 필수 입력
// 오류다(가장 바깥 호출 노드 위치, "(Function F) " 접두 — FunctionInput은 노드 접두가 없다).
TEST(MaterialFunctions_InputDefaults) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid inputs[] = {FunctionInputIdIn};
    const Guid outputs[] = {FunctionOutputIdOut};
    {
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function, true, 0.5f);
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveConstant(out) == 0.5f);
    }

    {
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function, true, 0.5f);
        nodegraph::GraphNode& input = function.graph.Main().nodes[0];
        function.graph.Connect(AddConstant(function.graph, 0.75f), "Result", input.id, "Preview");
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveConstant(out) == 0.75f);
    }

    {
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function);
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(!out.succeeded);
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, call));
        CHECK(HasMessageAt(out, call, "(Function F) Missing function input 'In'"));
    }

    {
        // 텍스처 입력은 미리보기 상수가 없다(UE CompilePreviewValue는 텍스처 객체 — Rocks는 Preview
        // 연결이 필요하다).
        FunctionFixture function(env, FunctionAssetF, "F");
        const Guid input =
            AddFunctionInput(function.graph, FunctionInputIdIn, FunctionInputType::Texture2D, true);
        const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
        function.graph.Connect(input, "Result", output, "A");
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        const Guid sample = main.Add("Material.TextureSample");
        main.Connect(call, PinKey(env, FunctionOutputIdOut), sample, "TextureObject");
        EmitEmissive(main, sample, "RGB");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(!out.succeeded);
        CHECK(HasMessageAt(out, call,
                           "(Function F) Missing Preview connection for function input 'In'"));
    }
}

// 호출 쪽 값은 입력 형으로 맞춘다(넓은 벡터 → 앞 성분, 좁은 벡터는 V1).
TEST(MaterialFunctions_InputCast) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAssetF, "F");
    const Guid input =
        AddFunctionInput(function.graph, FunctionInputIdIn, FunctionInputType::Vector3);
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
    function.graph.Connect(input, "Result", output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    const Guid inputs[] = {FunctionInputIdIn};
    const Guid outputs[] = {FunctionOutputIdOut};

    GraphFixture main(env);
    const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
    Constant2Properties narrow;
    narrow.r = 0.1f;
    narrow.g = 0.2f;
    main.Connect(main.Add("Material.Constant2", env.Save(narrow)), "Result", call,
                 PinKey(env, FunctionInputIdIn));
    EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::TypeMismatch, call));
}

// 함수 출력 연결 없음·참조 없음·에셋 없음·호출 사본의 입력 색인 오류는 호출 노드 위치다.
TEST(MaterialFunctions_CallErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid inputs[] = {FunctionInputIdIn};
    const Guid outputs[] = {FunctionOutputIdOut};
    {
        FunctionFixture function(env, FunctionAssetF, "F");
        AddFunctionInput(function.graph, FunctionInputIdIn, FunctionInputType::Scalar);
        const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, call));
        // UE는 함수 스택 안에서 낸다(경로에 그 함수 이름 — ME:14267).
        CHECK(HasMessageAt(out, call, "(Function F) Missing function output connection 'Result'"));
        REQUIRE(out.innerSites.Size() == 1);
        CHECK((out.innerSites[0].site == MaterialInnerSite{FunctionAssetF, output}));
    }

    {
        GraphFixture main(env);
        const Guid call = AddCall(main, Guid{}, inputs, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, nullptr, out));
        CHECK(HasMessageAt(out, call, "Missing Material Function"));
    }

    {
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, nullptr, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, call));
        CHECK(HasMessageAt(out, call, "Material function asset is not available"));
        CHECK(out.dependencies.IsEmpty());
    }

    {
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function);
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid stale[] = {FunctionInputIdIn, Guid{0x5354414c45ull, 9}};
        const Guid call = AddCall(main, FunctionAssetF, stale, outputs);
        main.Connect(AddConstant(main, 0.5f), "Result", call, PinKey(env, FunctionInputIdIn));
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        // 함수에서 없어진 입력은 이어지지 않았으면 아무 일도 없다.
        MaterialTranslation loose(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, loose));
        CHECK(loose.succeeded && loose.diagnostics.items.IsEmpty());
        CHECK(EmissiveConstant(loose) == 0.5f);

        // 이어졌으면 그 연결만 버리고 한 번 경고한다. 값을 두 번 읽어도 한 번이다.
        main.Connect(AddConstant(main, 0.25f), "Result", call, PinKey(env, stale[1]));
        main.Connect(call, PinKey(env, FunctionOutputIdOut), OutputNodeId, "PixelDepthOffset");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(out.succeeded);
        CHECK(EmissiveConstant(out) == 0.5f);
        REQUIRE(out.diagnostics.items.Size() == 1);
        CHECK(out.diagnostics.items[0].severity == nodegraph::GraphDiagnosticSeverity::Warning);
        CHECK(HasMessageAt(out, call, "Function (F) no longer has the input 'In'."));
    }

    {
        // 에디터가 사본을 맞춘 뒤에는 이름이 남지 않지만 연결은 그대로라서 똑같이 경고한다.
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function);
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        main.Connect(AddConstant(main, 0.5f), "Result", call, PinKey(env, FunctionInputIdIn));
        main.Connect(AddConstant(main, 0.25f), "Result", call,
                     PinKey(env, Guid{0x5354414c45ull, 9}));
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(out.succeeded && EmissiveConstant(out) == 0.5f);
        REQUIRE(out.diagnostics.items.Size() == 1);
        CHECK(HasMessageAt(out, call, "Function (F) no longer has a connected input."));
    }

    {
        // 쓰지 않는 호출에 남은 연결은 알리지 않는다.
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function);
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid stale[] = {Guid{0x5354414c45ull, 9}};
        const Guid call = AddCall(main, FunctionAssetF, stale, outputs);
        main.Connect(AddConstant(main, 0.25f), "Result", call, PinKey(env, stale[0]));
        EmitEmissive(main, AddConstant(main, 0.5f), "Result");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(out.succeeded && out.diagnostics.items.IsEmpty());
    }

    {
        // 쓰지 않는 호출 노드의 오류는 남지 않는다(UE도 쓰는 식만 compile한다).
        GraphFixture main(env);
        AddCall(main, FunctionAssetF, inputs, outputs);
        EmitEmissive(main, AddConstant(main, 0.5f), "Result");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, nullptr, out));
        CHECK(out.succeeded);
    }
}

// 함수 안 노드의 진단은 가장 바깥 호출 노드에 "(Function F|G) (Node <종류>) " 접두로 낸다. 쓰지
// 않는 출력의 오류는 남지 않는다.
TEST(MaterialFunctions_NestedDiagnostics) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture inner(env, FunctionAssetG, "G");
    const Guid broken = inner.graph.Add("Material.Abs");
    const Guid used = AddFunctionOutput(inner.graph, FunctionOutputIdOut);
    inner.graph.Connect(broken, "Result", used, "A");
    const Guid unused = AddFunctionOutput(inner.graph, FunctionOutputIdSecond, "Second");
    inner.graph.Connect(inner.graph.Add("Material.Sine"), "Result", unused, "A");

    FunctionFixture outer(env, FunctionAssetF, "F");
    const Guid innerOutputs[] = {FunctionOutputIdOut, FunctionOutputIdSecond};
    const Guid innerCall = AddCall(outer.graph, FunctionAssetG, {}, innerOutputs);
    const Guid outerOutput = AddFunctionOutput(outer.graph, FunctionOutputIdOut);
    outer.graph.Connect(innerCall, PinKey(env, FunctionOutputIdOut), outerOutput, "A");

    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(outer.snapshot));
    REQUIRE(sources.AddFunction(inner.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {FunctionOutputIdOut};
    const Guid call = AddCall(main, FunctionAssetF, {}, outputs);
    EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, call));
    CHECK(HasMessageAt(out, call, "(Function F|G) (Node Abs) Missing input Input"));
    // 안쪽 자리는 가장 안쪽 함수의 원본 노드다.
    REQUIRE(out.innerSites.Size() == 1 && out.diagnostics.items.Size() == 1);
    CHECK(out.innerSites[0].diagnostic == 0);
    CHECK((out.innerSites[0].site == MaterialInnerSite{FunctionAssetG, broken}));
    REQUIRE(out.dependencies.Size() == 2);
    CHECK(out.dependencies[0].asset == FunctionAssetF);
    CHECK(out.dependencies[1].asset == FunctionAssetG);
}

// 호출 경로에 같은 함수가 다시 나오면 V3다(그 호출 노드 — 함수 안이면 바깥 호출 위치).
TEST(MaterialFunctions_Recursion) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAssetF, "F");
    const Guid outputs[] = {FunctionOutputIdOut};
    const Guid self = AddCall(function.graph, FunctionAssetF, {}, outputs);
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
    function.graph.Connect(self, PinKey(env, FunctionOutputIdOut), output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid call = AddCall(main, FunctionAssetF, {}, outputs);
    EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::FunctionCycle, call));
    CHECK(HasMessageAt(out, call, "(Function F) Material function call is recursive: F"));
    REQUIRE(out.innerSites.Size() == 1);
    CHECK((out.innerSites[0].site == MaterialInnerSite{FunctionAssetF, self}));
}

// 호출 깊이가 MaxFunctionCallDepth(64)를 넘으면 V9다.
TEST(MaterialFunctions_DepthLimit) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    // 함수 k는 함수 k + 1을 부른다(마지막은 상수).
    Array<FunctionFixture*> chain(env.allocator);
    REQUIRE(chain.TryReserve(FunctionChainLength).IsOk());
    MemorySources sources(env.allocator);
    const Guid outputs[] = {FunctionOutputIdOut};
    bool ready = true;
    for (usize at = 0; at < FunctionChainLength; ++at) {
        FunctionFixture* function =
            new FunctionFixture(env, Guid{FunctionAssetHigh, 100 + at}, "C");
        const Guid output = AddFunctionOutput(function->graph, FunctionOutputIdOut);
        const Guid value =
            at + 1 < FunctionChainLength
                ? AddCall(function->graph, Guid{FunctionAssetHigh, 101 + at}, {}, outputs)
                : AddConstant(function->graph, 0.5f);
        function->graph.Connect(value,
                                at + 1 < FunctionChainLength ? PinKey(env, FunctionOutputIdOut)
                                                             : StringView("Result"),
                                output, "A");
        ready = chain.TryPushBack(function).IsOk() && sources.AddFunction(function->snapshot) &&
                function->graph.ready && ready;
    }

    GraphFixture main(env);
    const Guid call = AddCall(main, Guid{FunctionAssetHigh, 100}, {}, outputs);
    EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
    MaterialTranslation out(env.allocator);
    const bool translated = ready && TranslateWithSources(main, &sources, out).IsOk();
    for (FunctionFixture* function : chain) {
        delete function;
    }

    REQUIRE(translated);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::BudgetExceeded, call));
    CHECK(out.dependencies.Size() == FunctionChainLength - 1);
}

// MS-T9: 같은 함수를 두 번 부르면 공유가 아닌 파라미터는 호출마다 따로, shared는 하나다. V8은
// 공유 파라미터와 바깥 함수 인스턴스 override(12.9절 MS6c 4항 편차): 공유 P를 가진 G를 두 함수
// 인스턴스(FI1·FI2 — 기반 그래프가 G를 부른다)로 부른다. 두 인스턴스가 P를 다르게 덮으면 공유
// 정체가 하나라 번역의 ParameterConflict이고, 같게 덮으면 그 값 하나다.
TEST(MaterialFunctions_SharedParameterOverrideConflict) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr Guid FirstInstance{FunctionAssetHigh, 30};
    constexpr Guid SecondInstance{FunctionAssetHigh, 31};
    const Guid outputs[] = {FunctionOutputIdOut};
    FunctionFixture inner(env, FunctionAssetG, "G");
    const Guid parameter = AddScalarParameter(inner.graph, FunctionParameterId, "P", true);
    const Guid innerOutput = AddFunctionOutput(inner.graph, FunctionOutputIdOut);
    inner.graph.Connect(parameter, "Result", innerOutput, "A");
    const auto outer = [&](FunctionFixture& fixture) noexcept {
        const Guid call = AddCall(fixture.graph, FunctionAssetG, {}, outputs);
        const Guid output = AddFunctionOutput(fixture.graph, FunctionOutputIdOut);
        fixture.graph.Connect(call, PinKey(env, FunctionOutputIdOut), output, "A");
    };
    FunctionFixture first(env, FirstInstance, "FI1");
    FunctionFixture second(env, SecondInstance, "FI2");
    outer(first);
    outer(second);
    MaterialFunctionParameterOverride firstValue;
    firstValue.parameterId = FunctionParameterId;
    firstValue.type = MaterialParameterType::Scalar;
    firstValue.values[0] = 0.25;
    MaterialFunctionParameterOverride secondValue = firstValue;
    first.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(&firstValue, 1);
    second.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(&secondValue, 1);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(inner.snapshot));
    REQUIRE(sources.AddFunction(first.snapshot));
    REQUIRE(sources.AddFunction(second.snapshot));
    const auto translate = [&](MaterialTranslation& out) noexcept {
        GraphFixture main(env);
        const Guid a = AddCall(main, FirstInstance, {}, outputs);
        const Guid b = AddCall(main, SecondInstance, {}, outputs);
        const Guid add = main.Add("Material.Add");
        main.Connect(a, PinKey(env, FunctionOutputIdOut), add, "A");
        main.Connect(b, PinKey(env, FunctionOutputIdOut), add, "B");
        EmitEmissive(main, add, "Result");
        return TranslateWithSources(main, &sources, out).IsOk();
    };

    MaterialTranslation same(env.allocator);
    REQUIRE(translate(same));
    REQUIRE(same.succeeded);
    REQUIRE(same.module.Parameters().Size() == 1);
    CHECK(same.module.Parameters()[0].defaults[0] == 0.25);

    secondValue.values[0] = 0.75;
    MaterialTranslation differ(env.allocator);
    REQUIRE(translate(differ));
    CHECK(!differ.succeeded);
    CHECK(HasError(differ, MaterialDiagnosticCode::ParameterConflict));
}

// scope별이다.
TEST(MaterialFunctions_ParameterScopes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid outputs[] = {FunctionOutputIdOut};
    for (const bool shared : {false, true}) {
        FunctionFixture function(env, FunctionAssetF, "F");
        const Guid parameter = AddScalarParameter(function.graph, FunctionParameterId, "P", shared);
        const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
        function.graph.Connect(parameter, "Result", output, "A");
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid first = AddCall(main, FunctionAssetF, {}, outputs);
        const Guid second = AddCall(main, FunctionAssetF, {}, outputs);
        const Guid add = main.Add("Material.Add");
        main.Connect(first, PinKey(env, FunctionOutputIdOut), add, "A");
        main.Connect(second, PinKey(env, FunctionOutputIdOut), add, "B");
        EmitEmissive(main, add, "Result");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(out.module.Parameters().Size() == (shared ? 1u : 2u));
        for (const IrParameter& item : out.module.Parameters()) {
            CHECK(!(item.id == FunctionParameterId));
        }

        // 출처(12.8절 MS3d1): 소유는 함수 에셋, 공유면 Global·빈 경로, 아니면 FunctionCall·호출
        // 노드 하나(두 호출이 서로 다르다).
        Guid seenCalls[2] = {};
        usize seen = 0;
        for (const IrParameter& item : out.module.Parameters()) {
            const IrParameterOrigin* origin = out.module.FindParameterOrigin(item.id);
            REQUIRE(origin != nullptr);
            CHECK(origin->owner == FunctionAssetF);
            CHECK(origin->parameterId == FunctionParameterId);
            CHECK(origin->name.View() == StringView("P"));
            if (shared) {
                CHECK(origin->scope == ParameterScopeKind::Global);
                CHECK(origin->callPath.IsEmpty());
            } else {
                CHECK(origin->scope == ParameterScopeKind::FunctionCall);
                REQUIRE(origin->callPath.Size() == 1);
                CHECK((origin->callPath[0] == first || origin->callPath[0] == second));
                seenCalls[seen++] = origin->callPath[0];
            }
        }

        CHECK((shared || !(seenCalls[0] == seenCalls[1])));

        // 같은 함수의 정체는 번역마다 같다(쿠킹 키·인스턴스 override).
        MaterialTranslation again(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, again));
        REQUIRE(again.module.Parameters().Size() == out.module.Parameters().Size());
        CHECK(again.module.Parameters()[0].id == out.module.Parameters()[0].id);
    }

    // 주 그래프 VectorParameter "P"와 함수 안 ScalarParameter "P": 공유가 아니면 다른 scope라 V8이
    // 아니고, shared면 전역 scope라 V8이다.
    for (const bool shared : {false, true}) {
        FunctionFixture function(env, FunctionAssetF, "F");
        const Guid parameter = AddScalarParameter(function.graph, FunctionParameterId, "P", shared);
        const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
        function.graph.Connect(parameter, "Result", output, "A");
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        VectorParameterProperties vector(env.allocator);
        vector.parameterName = env.Intern("P");
        vector.parameterId = Guid{0x56454354ull, 1};
        const Guid tint = main.Add("Material.VectorParameter", env.Save(vector));
        const Guid call = AddCall(main, FunctionAssetF, {}, outputs);
        const Guid add = main.Add("Material.Add");
        main.Connect(call, PinKey(env, FunctionOutputIdOut), add, "A");
        main.Connect(tint, "RGB", add, "B");
        EmitEmissive(main, add, "Result");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasError(out, MaterialDiagnosticCode::ParameterConflict) == shared);
    }
}

// 출처의 호출 경로(12.8절 MS3d1): main → G(호출 g) → F(G 안 호출 f) → 파라미터면 callPath는 원본
// 노드 id [g, f]이고(사본 id가 아니다) 소유는 F다. 같은 F를 G 밖에서 직접 부르면 경로가 달라 정체도
// 다르다. 이름이 다른 같은 ParameterId는 ParameterConflict다.
TEST(MaterialFunctions_ParameterOriginPath) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid outputs[] = {FunctionOutputIdOut};
    FunctionFixture inner(env, FunctionAssetF, "F");
    const Guid parameter = AddScalarParameter(inner.graph, FunctionParameterId, "P", false);
    const Guid innerOutput = AddFunctionOutput(inner.graph, FunctionOutputIdOut);
    inner.graph.Connect(parameter, "Result", innerOutput, "A");
    FunctionFixture outer(env, FunctionAssetG, "G");
    const Guid innerCall = AddCall(outer.graph, FunctionAssetF, {}, outputs);
    const Guid outerOutput = AddFunctionOutput(outer.graph, FunctionOutputIdOut);
    outer.graph.Connect(innerCall, PinKey(env, FunctionOutputIdOut), outerOutput, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(inner.snapshot));
    REQUIRE(sources.AddFunction(outer.snapshot));
    GraphFixture main(env);
    const Guid outerCall = AddCall(main, FunctionAssetG, {}, outputs);
    const Guid directCall = AddCall(main, FunctionAssetF, {}, outputs);
    const Guid add = main.Add("Material.Add");
    main.Connect(outerCall, PinKey(env, FunctionOutputIdOut), add, "A");
    main.Connect(directCall, PinKey(env, FunctionOutputIdOut), add, "B");
    EmitEmissive(main, add, "Result");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Parameters().Size() == 2);
    REQUIRE(out.module.ParameterOrigins().Size() == 2);
    bool nestedSeen = false;
    bool directSeen = false;
    for (const IrParameterOrigin& origin : out.module.ParameterOrigins()) {
        CHECK(origin.owner == FunctionAssetF);
        CHECK(origin.scope == ParameterScopeKind::FunctionCall);
        if (origin.callPath.Size() == 2) {
            nestedSeen = true;
            CHECK(origin.callPath[0] == outerCall);
            CHECK(origin.callPath[1] == innerCall);
        } else {
            REQUIRE(origin.callPath.Size() == 1);
            directSeen = true;
            CHECK(origin.callPath[0] == directCall);
        }
    }

    CHECK(nestedSeen);
    CHECK(directSeen);

    // 주 그래프 파라미터 둘이 같은 ParameterId·같은 기본값인데 이름이 다르면 충돌이다.
    GraphFixture renamed(env);
    const Guid first = AddScalarParameter(renamed, FunctionParameterId, "P", false);
    const Guid second = AddScalarParameter(renamed, FunctionParameterId, "Q", false);
    const Guid sum = renamed.Add("Material.Add");
    renamed.Connect(first, "Result", sum, "A");
    renamed.Connect(second, "Result", sum, "B");
    EmitEmissive(renamed, sum, "Result");
    MaterialTranslation renamedOut(env.allocator);
    REQUIRE(TranslateWithSources(renamed, &sources, renamedOut));
    CHECK(HasError(renamedOut, MaterialDiagnosticCode::ParameterConflict));
}

// MaterialSample은 참조 머티리얼 출력 노드 Surface의 그래프를 펼친다(그 출력 노드·custom 출력은 이
// 머티리얼의 출력이 아니다). 자기 참조는 V3다.
TEST(MaterialFunctions_MaterialSample) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture referenced(env);
    EmitEmissive(referenced, AddConstant(referenced, 0.125f), "Result");
    MaterialGraphSnapshot snapshot;
    snapshot.asset = SampleAssetM;
    snapshot.name = "M";
    snapshot.document = &referenced.document;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddMaterial(snapshot));

    GraphFixture main(env);
    MaterialSampleProperties properties;
    properties.materialReference.assetId = AssetId{SampleAssetM};
    const Guid sample = main.Add("Material.MaterialSample", env.Save(properties));
    main.Connect(sample, "Front Material", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    CHECK(EmissiveConstant(out) == 0.125f);
    REQUIRE(out.dependencies.Size() == 1);
    CHECK(out.dependencies[0].role == MaterialDependencyRole::Material);

    GraphFixture self(env);
    MaterialSampleProperties selfProperties;
    selfProperties.materialReference.assetId = AssetId{TestAssetId};
    const Guid selfSample = self.Add("Material.MaterialSample", env.Save(selfProperties));
    self.Connect(selfSample, "Front Material", OutputNodeId, "Surface");
    MaterialTranslation selfOut(env.allocator);
    REQUIRE(TranslateWithSources(self, &sources, selfOut));
    CHECK(HasOnlyErrorAt(selfOut, MaterialDiagnosticCode::FunctionCycle, selfSample));
    CHECK(HasMessage(
        selfOut, "Material Sample cannot reference this material or one of it's child instances."));

    // 참조 머티리얼의 파라미터는 출처 소유가 그 머티리얼, 경로는 MaterialSample 노드다(12.8절
    // MS3d1).
    GraphFixture parameterized(env);
    EmitEmissive(parameterized,
                 AddScalarParameter(parameterized, FunctionParameterId, "Sampled", false),
                 "Result");
    MaterialGraphSnapshot parameterSnapshot;
    parameterSnapshot.asset = SampleAssetN;
    parameterSnapshot.name = "N";
    parameterSnapshot.document = &parameterized.document;
    REQUIRE(sources.AddMaterial(parameterSnapshot));
    GraphFixture viaSample(env);
    MaterialSampleProperties viaProperties;
    viaProperties.materialReference.assetId = AssetId{SampleAssetN};
    const Guid via = viaSample.Add("Material.MaterialSample", env.Save(viaProperties));
    viaSample.Connect(via, "Front Material", OutputNodeId, "Surface");
    MaterialTranslation viaOut(env.allocator);
    REQUIRE(TranslateWithSources(viaSample, &sources, viaOut));
    REQUIRE(viaOut.succeeded);
    REQUIRE(viaOut.module.ParameterOrigins().Size() == 1);
    const IrParameterOrigin& sampled = viaOut.module.ParameterOrigins()[0];
    CHECK(sampled.owner == SampleAssetN);
    CHECK(sampled.parameterId == FunctionParameterId);
    CHECK(sampled.scope == ParameterScopeKind::FunctionCall);
    REQUIRE(sampled.callPath.Size() == 1);
    CHECK(sampled.callPath[0] == via);
}

// 호출 입력이 그 호출의 출력에 기대면 순환(V2)이다.
TEST(MaterialFunctions_CallCycle) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAssetF, "F");
    BuildPassThrough(function);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid inputs[] = {FunctionInputIdIn};
    const Guid outputs[] = {FunctionOutputIdOut};
    const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
    const Guid sine = main.Add("Material.Sine");
    main.Connect(call, PinKey(env, FunctionOutputIdOut), sine, "Input");
    main.Connect(sine, "Result", call, PinKey(env, FunctionInputIdIn));
    EmitEmissive(main, sine, "Result");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(!out.succeeded);
    CHECK(HasError(out, MaterialDiagnosticCode::Cycle));
}

// 함수 사본 안의 이름 있는 재경유는 같은 호출의 사본 선언을 읽는다.
TEST(MaterialFunctions_NamedRerouteInFunction) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAssetF, "F");
    const Guid declaration = function.graph.Add("Material.NamedRerouteDeclaration");
    function.graph.Connect(AddConstant(function.graph, 0.4f), "Result", declaration, "Input");
    NamedRerouteUsageProperties usage;
    usage.declaration = declaration;
    const Guid use = function.graph.Add("Material.NamedRerouteUsage", env.Save(usage));
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
    function.graph.Connect(use, "Result", output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {FunctionOutputIdOut};
    const Guid first = AddCall(main, FunctionAssetF, {}, outputs);
    const Guid second = AddCall(main, FunctionAssetF, {}, outputs);
    const Guid add = main.Add("Material.Add");
    main.Connect(first, PinKey(env, FunctionOutputIdOut), add, "A");
    main.Connect(second, PinKey(env, FunctionOutputIdOut), add, "B");
    EmitEmissive(main, add, "Result");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    CHECK(EmissiveConstant(out) == 0.8f);
}

// 미리보기: 호출 쪽이 연결되면 Preview 하위 그래프는 번역하지 않고, 속성 집합 미리보기는
// EmissiveColor = previewValue.xyz다(UE CompilePreviewValue). 불투명 형 맞춤 문구는 UE 형 이름이다.
TEST(MaterialFunctions_PreviewRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const Guid inputs[] = {FunctionInputIdIn};
    const Guid outputs[] = {FunctionOutputIdOut};
    {
        FunctionFixture function(env, FunctionAssetF, "F");
        BuildPassThrough(function, true, 0.5f);
        const Guid broken = function.graph.Add("Material.Abs");
        function.graph.Connect(broken, "Result", function.graph.Main().nodes[0].id, "Preview");
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        main.Connect(AddConstant(main, 0.3f), "Result", call, PinKey(env, FunctionInputIdIn));
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveConstant(out) == 0.3f);
    }

    {
        FunctionFixture function(env, FunctionAssetF, "F");
        const Guid input = AddFunctionInput(function.graph, FunctionInputIdIn,
                                            FunctionInputType::MaterialAttributes, true, 0.25f);
        const Guid output = AddFunctionOutput(function.graph, FunctionOutputIdOut);
        function.graph.Connect(input, "Result", output, "A");
        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid call = AddCall(main, FunctionAssetF, inputs, outputs);
        const Guid breaker = main.Add("Material.BreakAttributes");
        main.Connect(call, PinKey(env, FunctionOutputIdOut), breaker, "MaterialAttributes");
        EmitEmissive(main, breaker, "EmissiveColor");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveConstant(out) == 0.25f);

        GraphFixture wrong(env);
        const Guid wrongCall = AddCall(wrong, FunctionAssetF, inputs, outputs);
        wrong.Connect(AddConstant(wrong, 0.3f), "Result", wrongCall,
                      PinKey(env, FunctionInputIdIn));
        const Guid wrongBreaker = wrong.Add("Material.BreakAttributes");
        wrong.Connect(wrongCall, PinKey(env, FunctionOutputIdOut), wrongBreaker,
                      "MaterialAttributes");
        EmitEmissive(wrong, wrongBreaker, "EmissiveColor");
        MaterialTranslation wrongOut(env.allocator);
        REQUIRE(TranslateWithSources(wrong, &sources, wrongOut));
        CHECK(HasMessageAt(wrongOut, wrongCall,
                           "(Function F) Cannot cast from float to MaterialAttributes for function "
                           "input 'In'"));
    }
}

// 없어진 출력, MaterialSample 오류, 같은 scope의 V8이다.
TEST(MaterialFunctions_MoreCallErrors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAssetF, "F");
    BuildPassThrough(function, true, 0.5f);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    const Guid stale{0x5354414c45ull, 9};
    {
        GraphFixture main(env);
        const Guid outputs[] = {FunctionOutputIdOut, stale};
        const Guid call = AddCall(main, FunctionAssetF, {}, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        // 함수에서 없어진 출력은 읽지 않으면 그만이다.
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(out.succeeded && out.diagnostics.items.IsEmpty());
        CHECK(EmissiveConstant(out) == 0.5f);
    }

    {
        GraphFixture main(env);
        const Guid outputs[] = {FunctionOutputIdOut};
        const Guid call = AddCall(main, FunctionAssetF, {}, outputs);
        EmitEmissive(main, call, PinKey(env, stale));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, call));
        CHECK(HasMessageAt(out, call, "Invalid function (F) output"));
    }

    GraphFixture headless(env);
    headless.Main().nodes.Clear();
    MaterialGraphSnapshot headlessSnapshot;
    headlessSnapshot.asset = SampleAssetM;
    headlessSnapshot.name = "M";
    headlessSnapshot.document = &headless.document;
    REQUIRE(sources.AddMaterial(headlessSnapshot));
    const struct {
        Guid asset;
        StringView message;
    } samples[] = {{Guid{}, "Material Sample has no material reference"},
                   {Guid{FunctionAssetHigh, 99}, "Material asset is not available"},
                   {SampleAssetM, "Referenced material has no Surface connection"}};
    for (const auto& item : samples) {
        GraphFixture main(env);
        MaterialSampleProperties properties;
        properties.materialReference.assetId = AssetId{item.asset};
        const Guid sample = main.Add("Material.MaterialSample", env.Save(properties));
        main.Connect(sample, "Front Material", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(!out.succeeded);
        CHECK(HasMessageAt(out, sample, item.message));
    }

    {
        // 고전 핀만 이은 머티리얼도 Surface 연결이 없다(UE MaterialSample은 FrontMaterial 식만
        // 컴파일한다 — 숨은 변환을 펼치지 않는다, 5.6.1절 MS11d).
        GraphFixture classic(env);
        classic.Connect(AddConstant(classic, 0.5f), "Result", OutputNodeId, "EmissiveColor");
        MaterialGraphSnapshot classicSnapshot;
        classicSnapshot.asset = SampleAssetClassic;
        classicSnapshot.name = "Classic";
        classicSnapshot.document = &classic.document;
        REQUIRE(sources.AddMaterial(classicSnapshot));
        GraphFixture main(env);
        MaterialSampleProperties properties;
        properties.materialReference.assetId = AssetId{SampleAssetClassic};
        const Guid sample = main.Add("Material.MaterialSample", env.Save(properties));
        main.Connect(sample, "Front Material", OutputNodeId, "Surface");
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(!out.succeeded);
        CHECK(HasMessageAt(out, sample, "Referenced material has no Surface connection"));
    }

    {
        // 같은 함수 안(같은 호출 scope)의 같은 이름 다른 종류는 V8이다.
        FunctionFixture conflicted(env, FunctionAssetG, "G");
        const Guid scalar = AddScalarParameter(conflicted.graph, FunctionParameterId, "P", false);
        VectorParameterProperties vector(env.allocator);
        vector.parameterName = env.Intern("P");
        vector.parameterId = Guid{0x56454354ull, 2};
        conflicted.graph.Add("Material.VectorParameter", env.Save(vector));
        const Guid output = AddFunctionOutput(conflicted.graph, FunctionOutputIdOut);
        conflicted.graph.Connect(scalar, "Result", output, "A");
        REQUIRE(sources.AddFunction(conflicted.snapshot));
        GraphFixture main(env);
        const Guid outputs[] = {FunctionOutputIdOut};
        const Guid call = AddCall(main, FunctionAssetG, {}, outputs);
        EmitEmissive(main, call, PinKey(env, FunctionOutputIdOut));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasErrorAt(out, MaterialDiagnosticCode::ParameterConflict, call));
    }
}

} // namespace material_functions_tests_file
