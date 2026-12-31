#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>

#include "MaterialFunctionFixture.h"
#include "MaterialGraphFixture.h"
#include "MaterialMemorySources.h"
#include "MaterialNodeTestSupport.h"
#include "MaterialRegisteredEnv.h"

// 모듈이 등록한 사용자 출력의 번역 시험이다(Docs/Design/Terrain 14.6.1절): 입력 수가 변하는 출력의
// 번호와 연결 없는 핀의 처리 셋, 정적 출력의 필수·기본값·선택 입력, 정점 빈도, 하나만 규칙, 속성
// 검사, 구현 전 노드의 진단, 출력 목록의 순서와 IR hash, 정의와 출력의 짝 검사, 모듈을 내린 뒤의
// 번역 결과. 출력마다의 물리 재질 목록(Docs/Design/MaterialSystem 21.4절): 순서, 빈 재질, 상한,
// 핀과 배열의 수, 정점 빈도, 함수 안의 노드.
using namespace rocks;
using namespace rocks::material;
namespace material_registered_outputs_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;
using namespace material_node_test_support;

namespace {

// 입력 수가 변하는 출력의 시험 입력 수와 연결하지 않는 번호다(두 자리 번호를 지난다).
constexpr usize WeightCount = 12;
constexpr usize OpenWeight = 5;
constexpr usize NoOpenWeight = WeightCount;

StringView OutputText(StringBuilder<>& builder, StringView prefix, usize index,
                      StringView suffix = {}) noexcept {
    builder << prefix << static_cast<uint32>(index) << suffix;
    CHECK(builder.Status().IsOk());
    return builder.View();
}

bool SourceHas(const MaterialGeneratedSource& source, StringView part) noexcept {
    return source.text.View().Contains(part, StringComparison::CaseSensitive);
}

bool SourceHasNumbered(const MaterialGeneratedSource& source, StringView prefix, usize index,
                       StringView suffix) noexcept {
    SystemAllocator allocator;
    StringBuilder<> text(allocator);
    return SourceHas(source, OutputText(text, prefix, index, suffix));
}

const IrResult* OutputResult(const MaterialTranslation& out, IrEntry entry, StringView name,
                             usize index) noexcept {
    SystemAllocator allocator;
    StringBuilder<> text(allocator);
    const StringView slot = OutputText(text, name, index);
    for (const IrResult& result : out.module.Results()) {
        if (result.entry == entry && result.slot == slot) {
            return &result;
        }
    }

    return nullptr;
}

const IrCustomOutput* ListedOutput(const MaterialTranslation& out, StringView name) noexcept {
    for (const IrCustomOutput& output : out.module.CustomOutputs()) {
        if (output.name == name) {
            return &output;
        }
    }

    return nullptr;
}

const nodegraph::GraphDiagnostic* FirstOutputError(const MaterialTranslation& out) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return &diagnostic;
        }
    }

    return nullptr;
}

bool GenerateOutputs(RegisteredEnv& scene, const MaterialTranslation& out,
                     MaterialGeneratedSource& source) noexcept {
    return WriteMaterialSource(scene.env.allocator, out.module, Traits(), TestAssetId, MainGraphId,
                               source)
               .IsOk() &&
           source.succeeded;
}

// 번호 k의 핀에 넣는 값이다.
float WeightValue(usize index) noexcept {
    return static_cast<float>(index) + 0.5f;
}

// 입력이 count개인 WeightsOutput 노드다. open 번호만 잇지 않고, hidden이면 마지막 원소를 숨긴다.
Guid AddWeights(GraphFixture& fixture, usize count, usize open = NoOpenWeight,
                bool hidden = false) noexcept {
    TranslatorEnv& env = fixture.env;
    LayerStackDefaults properties(env.allocator);
    for (usize index = 0; index < count; ++index) {
        LayerStackLayer layer(env.allocator);
        layer.visible = !hidden || index + 1 != count;
        fixture.ready = properties.layers.TryPushBack(Move(layer)).IsOk() && fixture.ready;
    }

    const Guid node = fixture.Add(WeightsOutputType, env.Save(properties));
    for (usize index = 0; index < count; ++index) {
        if (index != open) {
            StringBuilder<> pin(env.allocator);
            fixture.Connect(AddConstant(fixture, WeightValue(index)), "Result", node,
                            OutputText(pin, "Weight", index));
        }
    }

    return node;
}

// 물리 재질 시험의 에셋 id와 함수 id다.
constexpr Guid SoilMaterialId{0x5048ull, 1};
constexpr Guid RockMaterialId{0x5048ull, 2};
constexpr Guid PhysicalFunctionId{0x5048ull, 0x10};
constexpr Guid SecondPhysicalFunctionId{0x5048ull, 0x11};
constexpr Guid PhysicalFunctionOutputId{0x5048ull, 0x20};

// 물리 재질이 흙 하나뿐인 원본 공급이다.
class SoilOnlySources final : public MaterialSourceProvider {
public:
    const MaterialGraphSnapshot* FindFunction(Guid) const noexcept override {
        return nullptr;
    }

    const MaterialGraphSnapshot* FindMaterial(Guid) const noexcept override {
        return nullptr;
    }

    bool HasPhysicalMaterial(Guid asset) const noexcept override {
        return asset == SoilMaterialId;
    }
};

// 원소마다 물리 재질이 assets인 출력 노드다. 핀은 잇지 않는다.
Guid AddPhysical(GraphFixture& fixture, Span<const Guid> assets) noexcept {
    LayerStackDefaults properties(fixture.env.allocator);
    fixture.ready =
        MakePhysicalProperties(fixture.env.allocator, assets, properties) && fixture.ready;
    return fixture.Add(PhysicalOutputType, fixture.env.Save(properties));
}

bool SameMaterials(const MaterialTranslation& out, Span<const Guid> expected) noexcept {
    bool same = out.physicalMaterialOutputs.Size() == expected.Size();
    for (usize index = 0; same && index < expected.Size(); ++index) {
        same = out.physicalMaterialOutputs[index] == expected[index];
    }

    return same;
}

// 속성과 관계없이 핀이 하나인 잘못된 핀 함수다.
Result<void> OnePhysicalPin(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept {
    auto key = input.names.TryIntern("Weight0");
    return key ? out.Add(nodegraph::InputPin(key.Value(), ToPinTypeId(MaterialPinType::Numeric),
                                             "Weight"))
               : Result<void>::Failure(key.Error());
}

// 시험 노드에서 출력 정의만 바꾼 묶음이다.
MaterialNodeModuleDesc ModuleWithOutputs(Span<const MaterialCustomOutputKind> outputs) noexcept {
    MaterialNodeModuleDesc desc = TestNodeModule();
    desc.customOutputs = outputs;
    return desc;
}

// 문자열이 모두 고칠 수 있는 메모리에 있는 출력 노드 하나의 묶음이다. 모듈이 내려간 것을
// Overwrite로 흉내 낸다.
struct FadingModule {
    FadingModule() noexcept {
        pins[0] = MaterialInput(Text(pin), MaterialPinType::Float3, Text(pin), {},
                                MaterialPinFlags::HideValue);
        nodes[0] = MaterialNode(Text(type)).Pins(pins).Menu(Text(pin), "Test", "", Text(pin));
        inputs[0] = MaterialOutputInput(Text(pin), 3, 0.25f);
        outputs[0] = MaterialCustomOutput(Text(type), Text(name), Text(defineName), inputs);
        lists[0] = nodes;
    }

    template <usize Count>
    static StringView Text(const char (&text)[Count]) noexcept {
        return StringView(text, Count - 1);
    }

    MaterialNodeModuleDesc Desc(ModuleLease lease) noexcept {
        MaterialNodeModuleDesc desc;
        desc.name = "Fading";
        desc.definitions = lists;
        desc.customOutputs = outputs;
        desc.lease = Move(lease);
        return desc;
    }

    template <usize Count>
    static void Fill(char (&text)[Count]) noexcept {
        for (char& value : text) {
            value = '#';
        }
    }

    void Overwrite() noexcept {
        Fill(type);
        Fill(name);
        Fill(defineName);
        Fill(pin);
        inputs[0] = MaterialCustomOutputInput();
        outputs[0] = MaterialCustomOutputKind();
    }

    char type[12] = "Test.Fading";
    char name[11] = "TestFading";
    char defineName[11] = "TESTFADING";
    char pin[6] = "Color";
    MaterialPinDefinition pins[1];
    MaterialNodeDefinition nodes[1];
    MaterialCustomOutputInput inputs[1];
    MaterialCustomOutputKind outputs[1];
    Span<const MaterialNodeDefinition> lists[1];
};

} // namespace

// 입력 수가 변하는 출력은 핀 순서가 번호다. 연결이 없는 핀도 번호를 차지하고, 그 번호는 규칙마다
// 0·없음·오류다.
TEST(MaterialRegisteredOutputs_DynamicInputsKeepNumbers) {
    const MaterialCustomOutputMissing rules[] = {MaterialCustomOutputMissing::Zero,
                                                 MaterialCustomOutputMissing::Skip,
                                                 MaterialCustomOutputMissing::Error};
    for (const MaterialCustomOutputMissing rule : rules) {
        const MaterialCustomOutputKind outputs[] = {TestWeightsKind(rule), TestGlowKind()};
        RegisteredEnv scene(ModuleWithOutputs(outputs));
        REQUIRE(scene.ready);
        GraphFixture fixture(scene.env);
        const Guid node = AddWeights(fixture, WeightCount, OpenWeight);
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(scene.Translate(fixture, out));
        if (rule == MaterialCustomOutputMissing::Error) {
            CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, node));
            const nodegraph::GraphDiagnostic* error = FirstOutputError(out);
            REQUIRE(error != nullptr);
            CHECK(error->pin == scene.env.Intern("Weight5"));
            CHECK(error->message.View() == StringView("Input missing"));
            continue;
        }

        REQUIRE(out.succeeded);
        MaterialGeneratedSource source(scene.env.allocator);
        REQUIRE(GenerateOutputs(scene, out, source));
        CHECK(SourceHas(source, "#define MATERIAL_CUSTOM_OUTPUT_TESTWEIGHTS 12\n"));
        const IrCustomOutput* listed = ListedOutput(out, "TestWeights");
        REQUIRE(listed != nullptr);
        CHECK(listed->count == WeightCount);
        CHECK(listed->registered);
        for (usize index = 0; index < WeightCount; ++index) {
            const bool made = index != OpenWeight || rule == MaterialCustomOutputMissing::Zero;
            const IrResult* result = OutputResult(out, IrEntry::CustomOutput, "TestWeights", index);
            CHECK((result != nullptr) == made);
            CHECK(SourceHasNumbered(source, "#define MATERIAL_HAS_CUSTOM_OUTPUT_TESTWEIGHTS", index,
                                    " 1\n") == made);
            CHECK(SourceHasNumbered(source, "float4 EvaluateMaterialCustomOutput_TestWeights",
                                    index, "(in MaterialInputs c) {") == made);
            if (result == nullptr) {
                continue;
            }

            const IrValue& value = ValueOf(out, result->value);
            REQUIRE(value.op == IrOp::Constant);
            CHECK(value.type == IrFloat(4));
            CHECK(FloatOf(value, 0) == (index == OpenWeight ? 0.0f : WeightValue(index)));
            CHECK(FloatOf(value, 1) == 0.0f);
        }
    }
}

// 연결은 있지만 위쪽이 틀렸으면 위쪽 오류 하나뿐이다. 입력이 0개인 출력은 결과가 없다.
TEST(MaterialRegisteredOutputs_UpstreamErrorAndEmpty) {
    const MaterialCustomOutputKind outputs[] = {TestWeightsKind(MaterialCustomOutputMissing::Error),
                                                TestGlowKind()};
    RegisteredEnv scene(ModuleWithOutputs(outputs));
    REQUIRE(scene.ready);
    GraphFixture broken(scene.env);
    const Guid node = AddWeights(broken, 2, 1);
    const Guid unknown = broken.Add("Unregistered.Node");
    broken.Connect(unknown, "Out", node, "Weight1");
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(broken, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::UnknownNode, unknown));

    GraphFixture empty(scene.env);
    AddWeights(empty, 0);
    MaterialTranslation none(scene.env.allocator);
    REQUIRE(scene.Translate(empty, none));
    REQUIRE(none.succeeded);
    CHECK(none.module.CustomOutputs().IsEmpty());
    MaterialGeneratedSource source(scene.env.allocator);
    REQUIRE(GenerateOutputs(scene, none, source));
    CHECK(!SourceHas(source, "TESTWEIGHTS"));
}

// 모듈이 없어 종류를 모르는 출력 노드는 아무것도 읽지 않는 노드로 보인다. 출력이 빠진 것을
// Warning으로 알린다. 다른 노드가 읽는 모르는 노드와 꺼 둔 노드는 알리지 않는다.
TEST(MaterialRegisteredOutputs_UnknownOutputNodeWarns) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid output = fixture.Add("Unregistered.Output");
    const Guid read = fixture.Add("Unregistered.Node");
    const Guid sine = fixture.Add("Material.Sine");
    fixture.Connect(read, "Out", sine, "Input");
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", output, "Color");
    REQUIRE(fixture.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    CHECK(out.succeeded);
    usize warnings = 0;
    for (const nodegraph::GraphDiagnostic& item : out.diagnostics.items) {
        if (item.code == static_cast<uint32>(MaterialDiagnosticCode::UnknownNode)) {
            ++warnings;
            CHECK(item.severity == nodegraph::GraphDiagnosticSeverity::Warning);
            CHECK(item.node == output);
            CHECK(item.message.View().Contains("Unregistered.Output"));
        }
    }

    CHECK(warnings == 1);
}

// 정의의 입력 키와 핀 키가 대소문자만 다르면 같은 핀이다(등록 검사와 번역이 같은 비교를 쓴다).
TEST(MaterialRegisteredOutputs_InputKeyIgnoresCase) {
    const MaterialCustomOutputKind base = TestGlowKind();
    MaterialCustomOutputInput inputs[3];
    REQUIRE(base.inputs.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        inputs[index] = base.inputs[index];
    }

    inputs[0].key = "cOLOR";
    MaterialCustomOutputKind mixed = base;
    mixed.inputs = inputs;
    const MaterialCustomOutputKind outputs[] = {TestWeightsKind(MaterialCustomOutputMissing::Zero),
                                                mixed};
    RegisteredEnv scene(ModuleWithOutputs(outputs));
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", fixture.Add(GlowOutputType), "Color");
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(OutputResult(out, IrEntry::CustomOutput, "TestGlow", 0) != nullptr);
}

// 정적 출력: 필수 입력이 없으면 오류, 기본값이 있으면 그 값, 선택 입력은 연결했을 때만 만든다.
TEST(MaterialRegisteredOutputs_StaticInputs) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid glow = fixture.Add(GlowOutputType);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", glow, "Color");
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    const IrResult* color = OutputResult(out, IrEntry::CustomOutput, "TestGlow", 0);
    const IrResult* strength = OutputResult(out, IrEntry::CustomOutput, "TestGlow", 1);
    REQUIRE(color != nullptr && strength != nullptr);
    CHECK(ValueOf(out, color->value).type == IrFloat(4));
    CHECK(FloatOf(ValueOf(out, strength->value), 0) == 1.0f);
    CHECK(OutputResult(out, IrEntry::CustomOutput, "TestGlow", 2) == nullptr);
    MaterialGeneratedSource source(scene.env.allocator);
    REQUIRE(GenerateOutputs(scene, out, source));
    CHECK(SourceHas(source, "#define MATERIAL_CUSTOM_OUTPUT_TESTGLOW 3\n"));
    CHECK(SourceHas(source, "#define MATERIAL_HAS_CUSTOM_OUTPUT_TESTGLOW1 1\n"));
    CHECK(!SourceHas(source, "MATERIAL_HAS_CUSTOM_OUTPUT_TESTGLOW2"));

    GraphFixture missing(scene.env);
    const Guid lonely = missing.Add(GlowOutputType);
    missing.Connect(AddVarying(missing, 0.5f), "Result", lonely, "Shift");
    MaterialTranslation failed(scene.env.allocator);
    REQUIRE(scene.Translate(missing, failed));
    CHECK(HasOnlyErrorAt(failed, MaterialDiagnosticCode::MissingInput, lonely));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(failed);
    REQUIRE(error != nullptr);
    CHECK(error->pin == scene.env.Intern("Color"));
}

// 정점 빈도 출력은 정적이든 동적이든 이전 프레임 함수도 낸다. 속성 검사는 문맥이 둘이어도 한
// 번이다.
TEST(MaterialRegisteredOutputs_VertexFrequency) {
    const MaterialCustomOutputKind outputs[] = {
        TestWeightsKind(MaterialCustomOutputMissing::Zero, MaterialCustomOutputFrequency::Vertex),
        TestGlowKind(MaterialCustomOutputFrequency::Vertex)};
    RegisteredEnv scene(ModuleWithOutputs(outputs));
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    AddWeights(fixture, 2);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", fixture.Add(GlowOutputType), "Color");
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    MaterialGeneratedSource source(scene.env.allocator);
    REQUIRE(GenerateOutputs(scene, out, source));
    const StringView names[] = {"TestWeights", "TestGlow"};
    for (const StringView name : names) {
        CHECK(OutputResult(out, IrEntry::CustomOutput, name, 1) == nullptr);
        CHECK(OutputResult(out, IrEntry::CustomOutputVertex, name, 1) != nullptr);
        CHECK(OutputResult(out, IrEntry::CustomOutputVertexPrevious, name, 1) != nullptr);
    }

    CHECK(SourceHas(source, "float4 EvaluateMaterialCustomOutput_TestWeights1(in "
                            "MaterialVertexInputs c) {"));
    CHECK(SourceHas(source, "float4 EvaluateMaterialCustomOutputPrevious_TestGlow0(in "
                            "MaterialVertexInputs c) {"));

    GraphFixture hidden(scene.env);
    const Guid node = AddWeights(hidden, 2, NoOpenWeight, true);
    MaterialTranslation failed(scene.env.allocator);
    REQUIRE(scene.Translate(hidden, failed));
    CHECK(HasOnlyErrorAt(failed, MaterialDiagnosticCode::InvalidProperty, node));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(failed);
    REQUIRE(error != nullptr);
    CHECK(error->message.View() == HiddenWeightMessage);
}

// 같은 종류는 하나만이고, 아직 구현하지 않은 출력 노드는 조용히 버리지 않고 진단한다.
TEST(MaterialRegisteredOutputs_OnlyOneAndMissingPrerequisite) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    GraphFixture twice(scene.env);
    AddWeights(twice, 1);
    const Guid second = AddWeights(twice, 1);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(twice, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::UnsupportedCapability, second));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(out);
    REQUIRE(error != nullptr);
    CHECK(error->message.View() ==
          StringView("The material can contain only one Weights Output node"));

    const MaterialNodeDefinition waiting[] = {
        TestGlowNode.Missing(MaterialPrerequisite::TextureCollection)};
    const Span<const MaterialNodeDefinition> lists[] = {waiting};
    const MaterialCustomOutputKind outputs[] = {TestGlowKind()};
    MaterialNodeModuleDesc desc;
    desc.name = "Waiting";
    desc.definitions = lists;
    desc.customOutputs = outputs;
    RegisteredEnv later(Move(desc));
    REQUIRE(later.ready);
    GraphFixture fixture(later.env);
    const Guid glow = fixture.Add(GlowOutputType);
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", glow, "Color");
    MaterialTranslation missing(later.env.allocator);
    REQUIRE(later.Translate(fixture, missing));
    CHECK(HasOnlyErrorAt(missing, MaterialDiagnosticCode::PrerequisiteMissing, glow));
}

// 출력 목록은 엔진 노드 다음에 종류 이름 순이다(등록 순서가 아니다). 등록한 출력이 있을 때만 목록이
// IR hash에 들어간다.
TEST(MaterialRegisteredOutputs_OrderAndHash) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    const auto build = [](GraphFixture& fixture, bool registered) noexcept {
        if (registered) {
            AddWeights(fixture, 2);
            fixture.Connect(AddVarying(fixture, 0.5f), "Result", fixture.Add(GlowOutputType),
                            "Color");
        }

        fixture.Connect(AddVarying(fixture, 0.25f), "Result",
                        fixture.Add("Material.BentNormalOutput"), "Input");
    };
    GraphFixture mixed(scene.env);
    build(mixed, true);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(mixed, out));
    REQUIRE(out.succeeded);
    const Span<const IrCustomOutput> listed = out.module.CustomOutputs();
    REQUIRE(listed.Size() == 3);
    CHECK(listed[0].name == StringView("BentNormal"));
    CHECK(!listed[0].registered);
    CHECK(listed[1].name == StringView("TestGlow"));
    CHECK(listed[2].name == StringView("TestWeights"));
    CHECK(listed[2].registered);

    // 엔진 노드의 출력만 있으면 목록을 정해도 hash가 그대로이고, 등록이 없는 번역과 같다.
    GraphFixture builtin(scene.env);
    build(builtin, false);
    MaterialTranslation plain(scene.env.allocator);
    REQUIRE(scene.Translate(builtin, plain));
    REQUIRE(plain.succeeded);
    MaterialTranslation without(scene.env.allocator);
    REQUIRE(Translate(builtin, Traits(), without));
    REQUIRE(without.succeeded);
    const ContentHash hash = plain.module.Hash();
    CHECK(without.module.Hash() == hash);
    const IrCustomOutput engine[] = {
        {"BentNormal", "BENTNORMAL", MaterialCustomOutputFrequency::Pixel, 1, false}};
    REQUIRE(plain.module.SetCustomOutputs(engine));
    CHECK(plain.module.Hash() == hash);

    // 등록한 출력은 이름·정의 이름·빈도·수가 모두 hash를 바꾼다.
    const IrCustomOutput variants[] = {
        {"Glow", "GLOW", MaterialCustomOutputFrequency::Pixel, 1, true},
        {"Glare", "GLOW", MaterialCustomOutputFrequency::Pixel, 1, true},
        {"Glow", "GLARE", MaterialCustomOutputFrequency::Pixel, 1, true},
        {"Glow", "GLOW", MaterialCustomOutputFrequency::Vertex, 1, true},
        {"Glow", "GLOW", MaterialCustomOutputFrequency::Pixel, 2, true}};
    ContentHash seen[sizeof(variants) / sizeof(variants[0])];
    for (usize index = 0; index < sizeof(variants) / sizeof(variants[0]); ++index) {
        MaterialTranslation fresh(scene.env.allocator);
        REQUIRE(scene.Translate(builtin, fresh));
        REQUIRE(fresh.module.SetCustomOutputs(Span<const IrCustomOutput>(&variants[index], 1)));
        seen[index] = fresh.module.Hash();
        CHECK(!(seen[index] == hash));
        for (usize earlier = 0; earlier < index; ++earlier) {
            CHECK(!(seen[earlier] == seen[index]));
        }
    }
}

// 출력마다의 물리 재질은 배열 순서다. 같은 재질을 여러 번 쓸 수 있고, 다음 번역이 목록을 비운다.
TEST(MaterialRegisteredOutputs_PhysicalMaterialsInOrder) {
    RegisteredEnv scene(PhysicalOutputModule());
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid materials[] = {RockMaterialId, SoilMaterialId, RockMaterialId};
    const Guid node = AddPhysical(fixture, materials);
    // 잇지 않은 핀도 번호를 차지한다.
    fixture.Connect(AddVarying(fixture, 0.5f), "Result", node, "Weight1");
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(SameMaterials(out, materials));
    const IrCustomOutput* listed = ListedOutput(out, "TestPhysical");
    REQUIRE(listed != nullptr);
    CHECK(listed->count == out.physicalMaterialOutputs.Size());

    GraphFixture none(scene.env);
    REQUIRE(scene.Translate(none, out));
    REQUIRE(out.succeeded);
    CHECK(out.physicalMaterialOutputs.IsEmpty());

    GraphFixture empty(scene.env);
    AddPhysical(empty, {});
    REQUIRE(scene.Translate(empty, out));
    CHECK(out.succeeded);
    CHECK(out.physicalMaterialOutputs.IsEmpty());

    // 물리 재질을 주지 않는 종류는 입력 수가 변해도 목록이 없다.
    RegisteredEnv plain;
    REQUIRE(plain.ready);
    GraphFixture weights(plain.env);
    AddWeights(weights, 2);
    MaterialTranslation without(plain.env.allocator);
    REQUIRE(plain.Translate(weights, without));
    REQUIRE(without.succeeded);
    CHECK(without.physicalMaterialOutputs.IsEmpty());
}

// 빈 물리 재질은 그 핀의 오류다.
TEST(MaterialRegisteredOutputs_PhysicalMaterialNotSet) {
    RegisteredEnv scene(PhysicalOutputModule());
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid materials[] = {SoilMaterialId, Guid{}, RockMaterialId};
    const Guid node = AddPhysical(fixture, materials);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, node));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(out);
    REQUIRE(error != nullptr);
    CHECK(error->pin == scene.env.Intern("Weight1"));
    CHECK(error->message.View() == StringView("Physical material not set."));
}

// 원본 공급이 모르는 물리 재질은 그 핀의 오류다. 에셋을 확인하지 않는 공급이면 그대로 번역한다.
TEST(MaterialRegisteredOutputs_PhysicalMaterialMissing) {
    RegisteredEnv scene(PhysicalOutputModule());
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid materials[] = {SoilMaterialId, RockMaterialId};
    const Guid node = AddPhysical(fixture, materials);
    REQUIRE(fixture.ready);
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input = scene.InputOf(fixture, traits);
    const SoilOnlySources known;
    input.sources = &known;
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateMaterial(scene.env.allocator, input, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, node));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(out);
    REQUIRE(error != nullptr);
    CHECK(error->pin == scene.env.Intern("Weight1"));
    CHECK(error->message.View() ==
          StringView("Physical material is missing or is not a PhysicalMaterial asset"));

    const MemorySources unchecked(scene.env.allocator);
    input.sources = &unchecked;
    REQUIRE(TranslateMaterial(scene.env.allocator, input, out));
    CHECK(out.succeeded);
    CHECK(SameMaterials(out, materials));
}

// 물리 재질 출력은 입력이 16개까지다.
TEST(MaterialRegisteredOutputs_PhysicalMaterialLimit) {
    RegisteredEnv scene(PhysicalOutputModule());
    REQUIRE(scene.ready);
    Guid materials[MaxPhysicalMaterialOutputs + 1];
    for (usize index = 0; index <= MaxPhysicalMaterialOutputs; ++index) {
        materials[index] = Guid{SoilMaterialId.high, index + 1};
    }

    const Span<const Guid> all(materials, MaxPhysicalMaterialOutputs + 1);
    const Span<const Guid> most(materials, MaxPhysicalMaterialOutputs);
    GraphFixture full(scene.env);
    AddPhysical(full, most);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(full, out));
    CHECK(out.succeeded);
    CHECK(SameMaterials(out, most));

    GraphFixture over(scene.env);
    const Guid node = AddPhysical(over, all);
    REQUIRE(scene.Translate(over, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::BudgetExceeded, node));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(out);
    REQUIRE(error != nullptr);
    CHECK(error->message.View() ==
          StringView("Physical material output has 17 inputs, the maximum is 16"));
}

// 노드 모듈의 핀 함수가 배열과 다른 수를 내면 번호가 어긋난 목록을 만들지 않고 진단한다.
TEST(MaterialRegisteredOutputs_PhysicalPinsDifferFromElements) {
    const MaterialNodeDefinition nodes[] = {TestPhysicalNodes[0].DynamicPins(&OnePhysicalPin)};
    const Span<const MaterialNodeDefinition> lists[] = {nodes};
    MaterialNodeModuleDesc desc;
    desc.name = "Mismatched";
    desc.definitions = lists;
    desc.customOutputs = TestPhysicalOutputs;
    RegisteredEnv scene(Move(desc));
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid materials[] = {SoilMaterialId, RockMaterialId};
    const Guid node = AddPhysical(fixture, materials);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, node));
    const nodegraph::GraphDiagnostic* error = FirstOutputError(out);
    REQUIRE(error != nullptr);
    CHECK(error->message.View() ==
          StringView("Physical material output must have one input per element"));
}

// 정점 빈도 출력은 두 문맥에서 번역하지만 목록은 한 번 담는다.
TEST(MaterialRegisteredOutputs_PhysicalVertexFrequency) {
    const MaterialCustomOutputKind outputs[] = {
        TestPhysicalKind(MaterialCustomOutputFrequency::Vertex)};
    RegisteredEnv scene(PhysicalOutputModule(outputs));
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid materials[] = {SoilMaterialId, RockMaterialId};
    AddPhysical(fixture, materials);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(scene.Translate(fixture, out));
    REQUIRE(out.succeeded);
    CHECK(OutputResult(out, IrEntry::CustomOutputVertexPrevious, "TestPhysical", 1) != nullptr);
    CHECK(SameMaterials(out, materials));
}

// 함수 안의 노드도 이 머티리얼의 출력이다. 품질마다 다른 함수에 두어도 고르지 않은 쪽까지 펼치므로
// 둘이면 오류다.
TEST(MaterialRegisteredOutputs_PhysicalInsideFunctions) {
    RegisteredEnv scene(PhysicalOutputModule());
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    const Guid soil[] = {SoilMaterialId};
    const Guid rock[] = {RockMaterialId};
    FunctionFixture first(env, PhysicalFunctionId, "First");
    FunctionFixture second(env, SecondPhysicalFunctionId, "Second");
    AddPhysical(first.graph, soil);
    AddPhysical(second.graph, rock);
    FunctionFixture* const functions[] = {&first, &second};
    MemorySources sources(env.allocator);
    for (FunctionFixture* function : functions) {
        const Guid output = AddFunctionOutput(function->graph, PhysicalFunctionOutputId);
        function->graph.Connect(AddConstant(function->graph, 0.25f), "Result", output, "A");
        REQUIRE(function->graph.ready);
        REQUIRE(sources.AddFunction(function->snapshot));
    }

    const Guid outputs[] = {PhysicalFunctionOutputId};
    const MaterialTraitsDesc traits = Traits();
    const auto translate = [&](bool both, MaterialTranslation& out) noexcept {
        GraphFixture fixture(env);
        const Guid select = fixture.Add("Material.QualitySwitch");
        const Guid call = AddCall(fixture, PhysicalFunctionId, {}, outputs);
        const StringView pin = PinKey(env, PhysicalFunctionOutputId);
        fixture.Connect(call, pin, select, "Default");
        if (both) {
            fixture.Connect(AddCall(fixture, SecondPhysicalFunctionId, {}, outputs), pin, select,
                            "Low");
        }

        fixture.Connect(select, "Result", OutputNodeId, "AmbientOcclusion");
        MaterialTranslationInput input = scene.InputOf(fixture, traits);
        input.sources = &sources;
        return fixture.ready && TranslateMaterial(env.allocator, input, out).IsOk();
    };
    MaterialTranslation one(env.allocator);
    REQUIRE(translate(false, one));
    CHECK(one.succeeded);
    CHECK(SameMaterials(one, soil));

    MaterialTranslation two(env.allocator);
    REQUIRE(translate(true, two));
    CHECK(!two.succeeded);
    // 함수 안의 진단은 호출 경로와 노드 종류로 시작한다.
    CHECK(HasMessage(two, "(Function Second) (Node Test.PhysicalOutput) The material can contain "
                          "only one Physical Output node"));
}

// 정의와 출력의 짝이 맞지 않으면 등록하지 않는다.
TEST(MaterialRegisteredOutputs_RegistrationPairs) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    const auto rejects = [&](MaterialNodeModuleDesc desc) noexcept {
        auto registered = RegisterMaterialNodes(Move(desc), library);
        return !registered && registered.Error() == ErrorCode::InvalidArgument &&
               library.Revision() == start;
    };
    // 구현한 출력 노드에 출력 정의가 없다.
    CHECK(rejects(ModuleWithOutputs({})));
    const MaterialCustomOutputKind onlyGlow[] = {TestGlowKind()};
    CHECK(rejects(ModuleWithOutputs(onlyGlow)));

    // 같은 노드에 lowering과 출력이 함께 있다.
    const Span<const MaterialNodeDefinition> outputLists[] = {TestOutputNodes};
    const MaterialLoweringEntry both[] = {{GlowOutputType, &LowerChecker}};
    const MaterialLoweringTable bothTable{both};
    MaterialNodeModuleDesc desc = TestNodeModule();
    desc.definitions = outputLists;
    desc.lowerings = &bothTable;
    CHECK(rejects(Move(desc)));

    // 속성 검사는 이 묶음의 출력 하나에 하나씩이다.
    const MaterialOutputCheck notOutput[] = {{CheckerType, &CheckWeightsOutput}};
    const MaterialOutputCheck empty[] = {{WeightsOutputType, nullptr}};
    const MaterialOutputCheck repeated[] = {{WeightsOutputType, &CheckWeightsOutput},
                                            {"test.WEIGHTSoutput", &CheckWeightsOutput}};
    const Span<const MaterialOutputCheck> lists[] = {notOutput, empty, repeated};
    for (const Span<const MaterialOutputCheck> checks : lists) {
        const MaterialLoweringTable table{TestLoweringEntries, checks};
        MaterialNodeModuleDesc checked = TestNodeModule();
        checked.lowerings = &table;
        CHECK(rejects(Move(checked)));
    }

    // 출력만 있는 묶음은 lowering 테이블이 없어도 된다.
    MaterialNodeModuleDesc outputsOnly;
    outputsOnly.name = "Outputs";
    outputsOnly.definitions = outputLists;
    outputsOnly.customOutputs = TestOutputs;
    auto registered = RegisterMaterialNodes(Move(outputsOnly), library);
    CHECK(registered.IsOk());
}

// 번역 결과는 등록한 모듈보다 오래 산다: 모듈의 글을 덮어써도 slot·출력 이름·값 위치와 그 뒤에 만든
// 생성 코드가 맞다.
TEST(MaterialRegisteredOutputs_ResultOutlivesModule) {
    SystemAllocator allocator;
    FadingModule module;
    CountedModuleLease lease;
    MaterialTranslation out(allocator);
    {
        RegisteredEnv scene(module.Desc(lease.Acquire()));
        REQUIRE(scene.ready);
        CHECK(lease.count > 0);
        GraphFixture fixture(scene.env);
        fixture.Connect(AddVarying(fixture, 0.5f), "Result", fixture.Add("Test.Fading"), "Color");
        const MaterialTraitsDesc traits = Traits();
        REQUIRE(fixture.ready);
        REQUIRE(TranslateMaterial(allocator, scene.InputOf(fixture, traits), out));
        REQUIRE(out.succeeded);
    }

    CHECK(lease.count == 0);
    module.Overwrite();
    CHECK(OutputResult(out, IrEntry::CustomOutput, "TestFading", 0) != nullptr);
    const IrCustomOutput* listed = ListedOutput(out, "TestFading");
    REQUIRE(listed != nullptr);
    CHECK(listed->defineName == StringView("TESTFADING"));
    for (const IrValue& value : out.module.Values()) {
        CHECK(!value.site.pin.Contains("#"));
    }

    MaterialGeneratedSource source(allocator);
    REQUIRE(WriteMaterialSource(allocator, out.module, Traits(), TestAssetId, MainGraphId, source));
    REQUIRE(source.succeeded);
    CHECK(SourceHas(source, "#define MATERIAL_CUSTOM_OUTPUT_TESTFADING 1\n"));
    CHECK(SourceHas(source,
                    "float4 EvaluateMaterialCustomOutput_TestFading0(in MaterialInputs c) {"));
}

} // namespace material_registered_outputs_tests_file
