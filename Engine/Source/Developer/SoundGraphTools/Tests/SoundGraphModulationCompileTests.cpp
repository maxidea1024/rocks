#include "SoundGraphToolsTestEnv.h"

#include <SoundGraphTools/SoundGraphAssetTools.h>

// AU10f7c 모듈레이션 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.44절): 노드 속성의 에셋 id가
// 모듈레이터·매개변수 표 번호(settings.ints)가 되고 프로그램은 표 순서의 칸을 갖는다, 문서가 쓰는
// id 모음, 표에 없는 id는 UnresolvedModulator, 칸 한도 초과는 TooManyModulators다.
namespace sound_graph_modulation_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr uint64 ModulationIdHigh = 0x534e444d4f44554cull;
constexpr Guid FirstModulator{ModulationIdHigh, 1};
constexpr Guid SecondModulator{ModulationIdHigh, 2};
constexpr Guid MixParameter{ModulationIdHigh, 3};
constexpr Guid UnknownModulator{ModulationIdHigh, 9};

Array<uint8> Modulator(SoundToolsEnv& env, Guid asset) noexcept {
    SoundModulatorProperties properties;
    properties.modulatorAsset = AssetId{asset};
    return env.Save(properties);
}

Array<uint8> Mix(SoundToolsEnv& env, Guid first, Guid second, Guid parameter) noexcept {
    SoundMixModulatorsProperties properties;
    properties.firstAsset = AssetId{first};
    properties.secondAsset = AssetId{second};
    properties.parameterAsset = AssetId{parameter};
    return env.Save(properties);
}

Array<uint8> OutputName(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph modulation test output name was not assigned");
    }

    return env.Save(properties);
}

// 사인 → mono 출력이다(시험 바탕).
void AudioOutput(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
}

const SoundGraphNodeRecord* FindNode(const SoundGraphProgram& program, StringView id) noexcept {
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        if (node.type->id == id) {
            return &node;
        }
    }

    return nullptr;
}

// Modulator Value(두 번째 모듈레이터) → "Value", Mix(첫째, 없음, 매개변수) → "Mixed"다.
void ModulationDocument(SoundToolsEnv& env, SoundDocument& document, Guid valueAsset) noexcept {
    AudioOutput(document);
    const Guid value = document.Add("Sound.ModulatorValue", Modulator(env, valueAsset));
    const Guid mix =
        document.Add("Sound.MixModulators", Mix(env, FirstModulator, Guid{}, MixParameter));
    const Guid valueOutput = document.Add("Sound.ValueOutput.Float", OutputName(env, "Value"));
    const Guid mixOutput = document.Add("Sound.ValueOutput.Float", OutputName(env, "Mixed"));
    document.Connect(value, "Out", valueOutput, "Value");
    document.Connect(mix, "Out", mixOutput, "Value");
}

} // namespace

// 속성 id → 표 번호(없음은 −1), 프로그램 칸 수는 표 수다.
TEST(SoundGraphTools_ModulationCompiles) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    ModulationDocument(env, document, SecondModulator);
    REQUIRE(document.ready);
    const Guid modulators[] = {FirstModulator, SecondModulator};
    const Guid parameters[] = {MixParameter};
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {}, false, Span<const Guid>(modulators, 2),
                                     Span<const Guid>(parameters, 1));
    REQUIRE(compiled);
    CHECK(compiled.Value()->ModulatorSlots() == 2);
    CHECK(compiled.Value()->ModulationParameterSlots() == 1);
    const SoundGraphNodeRecord* value = FindNode(*compiled.Value(), "Sound.ModulatorValue");
    const SoundGraphNodeRecord* mix = FindNode(*compiled.Value(), "Sound.MixModulators");
    REQUIRE(value != nullptr);
    REQUIRE(mix != nullptr);
    CHECK(value->settings.ints[0] == 1);
    CHECK(mix->settings.ints[0] == 0);
    CHECK(mix->settings.ints[1] == -1);
    CHECK(mix->settings.ints[2] == 0);
}

// 문서가 쓰는 id 모음(모듈레이터·매개변수 따로, id 순, 중복·0 없음)이다.
TEST(SoundGraphTools_ModulationIds) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    ModulationDocument(env, document, FirstModulator);
    (void)document.Add("Sound.ModulatorValue", Modulator(env, SecondModulator));
    REQUIRE(document.ready);
    Array<Guid> modulators(env.allocator);
    Array<Guid> parameters(env.allocator);
    REQUIRE(
        CollectSoundGraphModulationIds(document.document, env.allocator, modulators, parameters));
    REQUIRE(modulators.Size() == 2);
    CHECK(modulators[0] == FirstModulator);
    CHECK(modulators[1] == SecondModulator);
    REQUIRE(parameters.Size() == 1);
    CHECK(parameters[0] == MixParameter);
}

// 표에 없는 id는 UnresolvedModulator, 칸 한도를 넘는 표는 TooManyModulators 오류다.
TEST(SoundGraphTools_ModulationErrors) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    {
        SoundDocument document(env);
        ModulationDocument(env, document, UnknownModulator);
        REQUIRE(document.ready);
        const Guid modulators[] = {FirstModulator};
        const Guid parameters[] = {MixParameter};
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!document.Compile(diagnostics, {}, false, Span<const Guid>(modulators, 1),
                                Span<const Guid>(parameters, 1)));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::UnresolvedModulator,
                            nodegraph::GraphDiagnosticSeverity::Error));
    }

    {
        SoundDocument document(env);
        AudioOutput(document);
        REQUIRE(document.ready);
        Guid modulators[MaxSoundGraphModulators + 1];
        for (uint32 index = 0; index <= MaxSoundGraphModulators; ++index) {
            modulators[index] = Guid{ModulationIdHigh, 100 + index};
        }

        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!document.Compile(diagnostics, {}, false,
                                Span<const Guid>(modulators, MaxSoundGraphModulators + 1), {}));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::TooManyModulators,
                            nodegraph::GraphDiagnosticSeverity::Error));
    }
}

} // namespace sound_graph_modulation_compile_tests_file
