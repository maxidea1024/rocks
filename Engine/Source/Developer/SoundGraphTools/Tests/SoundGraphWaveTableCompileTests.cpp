#include "SoundGraphToolsTestEnv.h"

#include <Platform/Memory.h>
#include <Base/InitializerList.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// AU10f10d2 WaveTable·bank 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.47절): 입력·상수·변수·
// 배열 원소의 bank 에셋 id가 bank 표 칸 번호가 된다, 프로그램은 표 순서의 칸을 갖고 형식 왕복에도
// 남는다, 문서·Patch가 쓰는 bank id 모음, 표에 없는 id는 UnresolvedWaveTableBank, 칸 한도 초과는
// TooManyWaveTableBanks, WaveTable 리터럴은 유한한 Float 표본 256개까지, WaveTable 입력 핀은 값
// 편집이 숨겨진다. f10e: WaveTable 노드 문서 → 컴파일 → 출력, Patch WaveTable 출력 펼치기.
namespace sound_graph_wave_table_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr uint64 BankIdHigh = 0x534e4442414e4bull;
constexpr Guid FirstBank{BankIdHigh, 1};
constexpr Guid SecondBank{BankIdHigh, 2};
constexpr Guid ThirdBank{BankIdHigh, 3};
constexpr Guid UnknownBank{BankIdHigh, 9};
constexpr Guid PatchAsset{0x534e445041544348ull, 0x57};
constexpr float TableSamples[] = {0.5f, -0.5f};
constexpr uint32 PositiveInfinityBits = 0x7f800000u;
constexpr uint32 QuietNanBits = 0x7fc00000u;

float FromBits(uint32 bits) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, &bits, sizeof(value));
    return value;
}

SoundArrayElementValue BankElement(SoundToolsEnv& env, Guid bank) noexcept {
    SoundArrayElementValue element(env.objects.ObjectAllocator());
    element.waveTableBankAsset = AssetId{bank};
    return element;
}

SoundArrayElementValue SampleElement(SoundToolsEnv& env, float sample) noexcept {
    SoundArrayElementValue element(env.objects.ObjectAllocator());
    element.floatValue = sample;
    return element;
}

// 그래프 입력 노드 속성이다(이름, bank, 배열 원소).
SoundGraphInputProperties InputRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphInputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph wave table test input name was not assigned");
    }

    return properties;
}

Array<uint8> BankInput(SoundToolsEnv& env, StringView name, Guid bank) noexcept {
    SoundGraphInputProperties properties = InputRecord(env, name);
    properties.waveTableBankAsset = AssetId{bank};
    return env.Save(properties);
}

Array<uint8> BankArrayInput(SoundToolsEnv& env, StringView name, Span<const Guid> banks) noexcept {
    SoundGraphInputProperties properties = InputRecord(env, name);
    for (const Guid& bank : banks) {
        if (!properties.arrayValue.TryPushBack(BankElement(env, bank))) {
            platform::Fatal("Sound graph wave table test bank element was not added");
        }
    }

    return env.Save(properties);
}

Array<uint8> TableInput(SoundToolsEnv& env, StringView name, Span<const float> samples) noexcept {
    SoundGraphInputProperties properties = InputRecord(env, name);
    for (const float sample : samples) {
        if (!properties.arrayValue.TryPushBack(SampleElement(env, sample))) {
            platform::Fatal("Sound graph wave table test sample was not added");
        }
    }

    return env.Save(properties);
}

Array<uint8> BankArrayConstant(SoundToolsEnv& env, Span<const Guid> banks) noexcept {
    SoundConstantProperties properties(env.objects.ObjectAllocator());
    for (const Guid& bank : banks) {
        if (!properties.arrayValue.TryPushBack(BankElement(env, bank))) {
            platform::Fatal("Sound graph wave table test constant element was not added");
        }
    }

    return env.Save(properties);
}

Array<uint8> BankVariable(SoundToolsEnv& env, StringView name, Guid initial) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph wave table test variable name was not assigned");
    }

    properties.waveTableBankAsset = AssetId{initial};
    return env.Save(properties);
}

Array<uint8> OutputRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundGraphOutputProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph wave table test output name was not assigned");
    }

    return env.Save(properties);
}

// 사인 → mono 출력이다(그래프가 출력을 갖게 한다).
void SineOutput(SoundDocument& document) noexcept {
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
}

// 값(Float로 자동 변환) → Gain(Float → Audio 자동 변환) → mono 출력이다(출력 표본 = 값).
void ValueOutput(SoundDocument& document, Guid from, StringView pin) noexcept {
    const Guid multiply = document.Add("Sound.Multiply.Float");
    SoundPinValue one(document.env.objects.ObjectAllocator());
    one.floatValue = 1.0f;
    document.SetValue(multiply, "B", one);
    const Guid gain = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(from, pin, multiply, "A");
    document.Connect(multiply, "Out", gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
}

SoundGraphCompileInput InputOf(SoundDocument& document, Span<const Guid> banks,
                               const SoundGraphPatchProvider* patches = nullptr) noexcept {
    if (!nodegraph::CanonicalizeGraphDocument(document.document, nullptr, document.env.names,
                                              document.env.allocator)) {
        platform::Fatal("Sound graph wave table test document was not canonicalized");
    }

    SoundToolsEnv& env = document.env;
    return SoundGraphCompileInput{document.document, env.registry, env.catalog, env.names, {},
                                  SoundTestAssetId,  false,        {},          {},        {},
                                  patches,           banks};
}

Result<SharedPtr<const SoundGraphProgram>>
CompileWith(SoundDocument& document, Span<const Guid> banks,
            nodegraph::GraphDiagnosticList& diagnostics,
            const SoundGraphPatchProvider* patches = nullptr) noexcept {
    return CompileSoundGraph(InputOf(document, banks, patches), document.env.allocator,
                             diagnostics);
}

const SoundGraphInput* FindInput(const SoundGraphProgram& program, StringView name) noexcept {
    for (const SoundGraphInput& input : program.Inputs()) {
        if (input.name.View() == name) {
            return &input;
        }
    }

    return nullptr;
}

// bank 배열 원소 index의 프로그램 칸 번호다(원소 = 저장소 한 칸).
int64 BankSlotAt(const SoundGraphArray& array, uint32 index) noexcept {
    return static_cast<int64>(array.storage[index]);
}

// count칸 bank 스냅숏이다(bank는 모두 없음 — 칸 수만 맞춘다).
SharedPtr<const SoundGeneratorWaveTableBanks> EmptyBanks(Allocator& allocator,
                                                         uint32 count) noexcept {
    auto made = SharedPtr<SoundGeneratorWaveTableBanks>::TryMake(allocator);
    if (!made) {
        platform::Fatal("Sound graph wave table test bank table was not allocated");
    }

    made.Value()->count = count;
    return SharedPtr<const SoundGeneratorWaveTableBanks>(Move(made.Value()));
}

// 입력 셋(Bank·Banks·Table)과 사인 출력 문서다.
void InputDocument(SoundDocument& document, Guid bank) noexcept {
    SoundToolsEnv& env = document.env;
    const Guid banks[] = {SecondBank, Guid{}, FirstBank};
    (void)document.Add("Sound.Input.WaveTableBank", BankInput(env, "Bank", bank));
    (void)document.Add("Sound.Input.WaveTableBankArray",
                       BankArrayInput(env, "Banks", Span<const Guid>(banks)));
    (void)document.Add("Sound.Input.WaveTable",
                       TableInput(env, "Table", Span<const float>(TableSamples)));
    SineOutput(document);
}

Array<uint8> BankConstant(SoundToolsEnv& env, Guid bank) noexcept {
    SoundConstantProperties properties(env.objects.ObjectAllocator());
    properties.waveTableBankAsset = AssetId{bank};
    return env.Save(properties);
}

// value 노드의 pin(WaveTableBank) → Set(bank 배열 상수 [FirstBank]의 Value) → Num → 출력이다. Set이
// 남아 받는 핀 기본값이 프로그램 상수가 된다.
void BankValueDocument(SoundDocument& document, Guid value, StringView pin) noexcept {
    const Guid banks[] = {FirstBank};
    const Guid array = document.Add("Sound.Constant.WaveTableBankArray",
                                    BankArrayConstant(document.env, Span<const Guid>(banks)));
    const Guid set = document.Add("Sound.ArraySet.WaveTableBank");
    const Guid count = document.Add("Sound.ArrayNum.WaveTableBank");
    document.Connect(array, "Value", set, "Init Array");
    document.Connect(value, pin, set, "Value");
    document.Connect(set, "Array", count, "Array");
    ValueOutput(document, count, "Num");
}

// 프로그램 상수 중 WaveTableBank 값의 칸 번호다(없으면 −2).
int32 BankConstantSlot(const SoundGraphProgram& program) noexcept {
    constexpr int32 Missing = -2;
    int32 slot = Missing;
    for (const SoundGraphConstant& constant : program.Constants()) {
        slot = constant.value.type == SoundPinType::WaveTableBank ? constant.value.intValue : slot;
    }

    return slot;
}

// 표 [0, 1, 0, −1](Float, finalValue 0.5) 하나인 bank 하나의 스냅숏이다(Evaluate Input 0.25 → 1).
SharedPtr<const SoundGeneratorWaveTableBanks> RampBanks(Allocator& allocator) noexcept {
    auto bank = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    auto made = SharedPtr<SoundGeneratorWaveTableBanks>::TryMake(allocator);
    if (!bank || !made) {
        platform::Fatal("Sound graph wave table test bank was not allocated");
    }

    const float samples[] = {0.0f, 1.0f, 0.0f, -1.0f};
    audio::WaveTableData table(allocator);
    if (!table.Assign(audio::WaveTableBitDepth::Float, Span<const float>(samples), 0.5f) ||
        !bank.Value()->tables.TryPushBack(Move(table))) {
        platform::Fatal("Sound graph wave table test table was not assigned");
    }

    made.Value()->banks[made.Value()->count++] = WaveTableBankRef(Move(bank.Value()));
    return SharedPtr<const SoundGeneratorWaveTableBanks>(Move(made.Value()));
}

// node의 Float 핀 pin 기본값을 value로 둔다.
void SetFloatPin(SoundDocument& document, Guid node, StringView pin, float value) noexcept {
    SoundPinValue pinValue(document.env.objects.ObjectAllocator());
    pinValue.floatValue = value;
    document.SetValue(node, pin, pinValue);
}

} // namespace

// 입력 기본값의 bank id → 칸 번호(배열 원소도 — 0 id는 없음), WaveTable 리터럴은 Float 배열이고
// 프로그램 칸 수는 표 수다. 형식 왕복에도 같고, 칸이 있으면 같은 수의 스냅숏이 있어야 만든다.
TEST(SoundGraphTools_WaveTableBankInputs) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    InputDocument(document, SecondBank);
    REQUIRE(document.ready);
    const Guid table[] = {FirstBank, SecondBank};
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, Span<const Guid>(table), diagnostics);
    REQUIRE(compiled);
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteSoundGraphProgram(*compiled.Value(), bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), env.allocator);
    REQUIRE(read);
    for (const SharedPtr<const SoundGraphProgram>& program : {compiled.Value(), read.Value()}) {
        CHECK(program->WaveTableBankSlots() == 2);
        const SoundGraphInput* bank = FindInput(*program, "Bank");
        const SoundGraphInput* banks = FindInput(*program, "Banks");
        const SoundGraphInput* samples = FindInput(*program, "Table");
        REQUIRE(bank != nullptr && banks != nullptr && samples != nullptr);
        CHECK(bank->type == SoundPinType::WaveTableBank);
        CHECK(bank->defaultValue.intValue == 1);
        REQUIRE(banks->defaultValue.arrayValue != nullptr);
        CHECK(banks->defaultValue.arrayValue->type == SoundPinType::WaveTableBankArray);
        REQUIRE(banks->defaultValue.arrayValue->count == 3);
        CHECK(BankSlotAt(*banks->defaultValue.arrayValue, 0) == 1);
        CHECK(BankSlotAt(*banks->defaultValue.arrayValue, 1) == NoSoundClip);
        CHECK(BankSlotAt(*banks->defaultValue.arrayValue, 2) == 0);
        REQUIRE(samples->defaultValue.arrayValue != nullptr);
        CHECK(samples->type == SoundPinType::WaveTable);
        CHECK(samples->defaultValue.arrayValue->type == SoundPinType::FloatArray);
        CHECK(samples->defaultValue.arrayValue->count == 2);
    }

    CHECK(!SoundGraphInstance::TryCreate(read.Value(), SoundNodeEnvironment{}, env.allocator));
    CHECK(SoundGraphInstance::TryCreate(read.Value(), SoundNodeEnvironment{}, env.allocator, {},
                                        EmptyBanks(env.allocator, 2)));
}

// 문서가 쓰는 bank id 모음(입력·상수·변수·핀 기본값·배열 원소 — id 순, 중복·0 없음)이다. Clip id
// 모음에는 들지 않는다.
TEST(SoundGraphTools_WaveTableBankIds) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    InputDocument(document, ThirdBank);
    const Guid constants[] = {ThirdBank, SecondBank};
    (void)document.Add("Sound.Constant.WaveTableBankArray",
                       BankArrayConstant(env, Span<const Guid>(constants)));
    const Guid set =
        document.Add("Sound.VariableSet.WaveTableBank", BankVariable(env, "Chosen", FirstBank));
    SoundPinValue value(env.objects.ObjectAllocator());
    value.waveTableBankAsset = AssetId{SecondBank};
    document.SetValue(set, "Value", value);
    REQUIRE(document.ready);
    Array<Guid> banks(env.allocator);
    REQUIRE(CollectSoundGraphWaveTableBankIds(document.document, env.allocator, banks));
    REQUIRE(banks.Size() == 3);
    CHECK(banks[0] == FirstBank);
    CHECK(banks[1] == SecondBank);
    CHECK(banks[2] == ThirdBank);
    Array<Guid> clips(env.allocator);
    REQUIRE(CollectSoundGraphClipIds(document.document, env.allocator, clips));
    CHECK(clips.IsEmpty());
}

// 표에 없는 id(값·배열 원소)는 UnresolvedWaveTableBank, 칸 한도를 넘는 표는 TooManyWaveTableBanks
// 오류다.
TEST(SoundGraphTools_WaveTableBankErrors) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const Guid table[] = {FirstBank, SecondBank};
    {
        SoundDocument document(env);
        InputDocument(document, UnknownBank);
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, Span<const Guid>(table), diagnostics));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::UnresolvedWaveTableBank));
    }

    {
        SoundDocument document(env);
        const Guid unknown[] = {FirstBank, UnknownBank};
        (void)document.Add("Sound.Constant.WaveTableBankArray",
                           BankArrayConstant(env, Span<const Guid>(unknown)));
        SineOutput(document);
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, Span<const Guid>(table), diagnostics));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::UnresolvedWaveTableBank));
    }

    {
        SoundDocument document(env);
        InputDocument(document, FirstBank);
        REQUIRE(document.ready);
        Guid many[MaxSoundGraphWaveTableBanks + 1];
        for (uint32 index = 0; index <= MaxSoundGraphWaveTableBanks; ++index) {
            many[index] = Guid{BankIdHigh, 100 + index};
        }

        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, Span<const Guid>(many, MaxSoundGraphWaveTableBanks + 1),
                           diagnostics));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::TooManyWaveTableBanks));

        // 한도만큼은 된다(마지막 칸 번호 15).
        SoundDocument fits(env);
        (void)fits.Add("Sound.Input.WaveTableBank",
                       BankInput(env, "Bank", many[MaxSoundGraphWaveTableBanks - 1]));
        SineOutput(fits);
        REQUIRE(fits.ready);
        nodegraph::GraphDiagnosticList fitDiagnostics(env.allocator);
        auto compiled =
            CompileWith(fits, Span<const Guid>(many, MaxSoundGraphWaveTableBanks), fitDiagnostics);
        REQUIRE(compiled);
        CHECK(compiled.Value()->WaveTableBankSlots() == MaxSoundGraphWaveTableBanks);
        const SoundGraphInput* bank = FindInput(*compiled.Value(), "Bank");
        REQUIRE(bank != nullptr);
        CHECK(bank->defaultValue.intValue == static_cast<int32>(MaxSoundGraphWaveTableBanks - 1));
    }
}

// WaveTable 리터럴: 256 표본까지 되고 257은 InvalidProperties, 무한·NaN 표본도 InvalidProperties다.
TEST(SoundGraphTools_WaveTableLiteralLimits) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto compileTable = [&](Span<const float> samples,
                                  nodegraph::GraphDiagnosticList& diagnostics) noexcept {
        SoundDocument document(env);
        (void)document.Add("Sound.Input.WaveTable", TableInput(env, "Table", samples));
        SineOutput(document);
        if (!document.ready) {
            platform::Fatal("Sound graph wave table test literal document was not built");
        }

        return CompileWith(document, {}, diagnostics).IsOk();
    };

    float full[MaxSoundGraphArray + 1] = {};
    nodegraph::GraphDiagnosticList fits(env.allocator);
    CHECK(compileTable(Span<const float>(full, MaxSoundGraphArray), fits));
    nodegraph::GraphDiagnosticList over(env.allocator);
    CHECK(!compileTable(Span<const float>(full, MaxSoundGraphArray + 1), over));
    CHECK(HasDiagnostic(over, SoundGraphDiagnosticCode::InvalidProperties));
    for (const uint32 bits : {PositiveInfinityBits, QuietNanBits}) {
        const float samples[] = {0.0f, FromBits(bits)};
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!compileTable(Span<const float>(samples), diagnostics));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::InvalidProperties));
    }
}

// WaveTable 입력 핀은 값 편집이 숨겨지고 bank 입력 핀은 편집된다. WaveTable·bank 값 출력은 Patch
// 전용이다.
TEST(SoundGraphTools_WaveTablePins) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid table = document.Add("Sound.ValueOutput.WaveTable", OutputRecord(env, "Table"));
    const Guid bank = document.Add("Sound.ValueOutput.WaveTableBank", OutputRecord(env, "Bank"));
    REQUIRE(document.ready);
    const nodegraph::Graph& graph = document.Graph(SoundMainGraphId);
    nodegraph::PinList tablePins(env.allocator);
    nodegraph::PinList bankPins(env.allocator);
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(table), tablePins));
    REQUIRE(env.registry.CollectPins(document.document, graph, *document.Find(bank), bankPins));
    REQUIRE(tablePins.Size() == 1 && bankPins.Size() == 1);
    CHECK(tablePins.View()[0].valuePolicy == nodegraph::PinValuePolicy::Hidden);
    CHECK(tablePins.View()[0].type == static_cast<nodegraph::PinTypeId>(SoundPinType::WaveTable));
    CHECK(bankPins.View()[0].valuePolicy == nodegraph::PinValuePolicy::Editable);
    const nodegraph::PinTypeTable& types = env.catalog.Schema().PinTypes();
    REQUIRE(types.Count() == SoundPinTypeCount);
    CHECK(types.types[static_cast<usize>(SoundPinType::WaveTable)].name == "WaveTable");
    CHECK(types.types[static_cast<usize>(SoundPinType::WaveTableBankArray)].name ==
          "WaveTableBankArray");

    SineOutput(document);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    CHECK(!CompileWith(document, {}, diagnostics));
    CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::PatchOnlyNode));
}

// Patch 안 bank도 바깥 표 모음에 들고 바깥 표 번호로 풀린다: Patch "Banks"의 bank 배열 상수
// (2원소) → Num → 값 출력 Count, 바깥은 Count를 출력한다(출력 표본 2).
TEST(SoundGraphTools_WaveTableBankPatch) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    const Guid patchBanks[] = {ThirdBank, FirstBank};
    const Guid constant = patch.Add("Sound.Constant.WaveTableBankArray",
                                    BankArrayConstant(env, Span<const Guid>(patchBanks)));
    const Guid count = patch.Add("Sound.ArrayNum.WaveTableBank");
    const Guid output = patch.Add("Sound.ValueOutput.Int", OutputRecord(env, "Count"));
    patch.Connect(constant, "Value", count, "Array");
    patch.Connect(count, "Num", output, "Value");
    REQUIRE(patch.ready);
    REQUIRE(
        nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, env.names, env.allocator));
    SoundGraphPatchSources sources(env.allocator);
    REQUIRE(sources.Add(PatchAsset, "Banks", patch.document));

    SoundDocument document(env);
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = AssetId{PatchAsset};
    SoundPatchPin pin(env.objects.ObjectAllocator());
    pin.type = static_cast<int32>(SoundPinType::Int);
    REQUIRE(pin.name.TryAssign("Count"));
    REQUIRE(properties.outputs.TryPushBack(Move(pin)));
    const Guid call = document.Add("Sound.Patch", env.Save(properties));
    ValueOutput(document, call, "Count");
    REQUIRE(document.ready);

    Array<Guid> banks(env.allocator);
    REQUIRE(CollectSoundGraphWaveTableBankIds(document.document, env.allocator, banks, &sources));
    REQUIRE(banks.Size() == 2);
    CHECK(banks[0] == FirstBank);
    CHECK(banks[1] == ThirdBank);
    Array<Guid> withoutPatches(env.allocator);
    REQUIRE(CollectSoundGraphWaveTableBankIds(document.document, env.allocator, withoutPatches));
    CHECK(withoutPatches.IsEmpty());

    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, banks.View(), diagnostics, &sources);
    REQUIRE(compiled);
    CHECK(compiled.Value()->WaveTableBankSlots() == 2);
    auto instance = SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{},
                                                  env.allocator, {}, EmptyBanks(env.allocator, 2));
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(instance.Value()->Output(0)[0] == 2.0f);
}

// bank 단일 상수·bank 변수 처음 값도 칸 번호가 되고, 같은 변수의 처음 bank가 다르면
// VariableMismatch다.
TEST(SoundGraphTools_WaveTableBankConstantAndVariable) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const Guid table[] = {FirstBank, SecondBank};
    {
        SoundDocument document(env);
        const Guid constant =
            document.Add("Sound.Constant.WaveTableBank", BankConstant(env, SecondBank));
        BankValueDocument(document, constant, "Value");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = CompileWith(document, Span<const Guid>(table), diagnostics);
        REQUIRE(compiled);
        CHECK(BankConstantSlot(*compiled.Value()) == 1);
    }

    {
        SoundDocument document(env);
        const Guid get =
            document.Add("Sound.VariableGet.WaveTableBank", BankVariable(env, "Chosen", FirstBank));
        BankValueDocument(document, get, "Value");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = CompileWith(document, Span<const Guid>(table), diagnostics);
        REQUIRE(compiled);
        CHECK(BankConstantSlot(*compiled.Value()) == 0);
    }

    {
        SoundDocument document(env);
        const Guid get =
            document.Add("Sound.VariableGet.WaveTableBank", BankVariable(env, "Chosen", FirstBank));
        (void)document.Add("Sound.VariableSet.WaveTableBank",
                           BankVariable(env, "Chosen", SecondBank));
        BankValueDocument(document, get, "Value");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        CHECK(!CompileWith(document, Span<const Guid>(table), diagnostics));
        CHECK(HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::VariableMismatch));
    }
}

// WaveTable 노드 문서(3.57.47절 f10e1): bank 입력 → Get(색인 0) → Evaluate(Input 0.25)와 bank
// 입력 → Bank Evaluate(Input 0.25)를 더해 출력한다(1 + 1 = 2). 핀 키는 UE 이름이고 분류는
// WaveTables다.
TEST(SoundGraphTools_WaveTableNodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid bank = document.Add("Sound.Input.WaveTableBank", BankInput(env, "Bank", FirstBank));
    const Guid get = document.Add("Sound.WaveTableGet");
    const Guid evaluate = document.Add("Sound.WaveTableEvaluate");
    const Guid bankEvaluate = document.Add("Sound.WaveTableBankEvaluate");
    const Guid add = document.Add("Sound.Add.Float");
    document.Connect(bank, "Value", get, "WaveTableBank");
    document.Connect(get, "Out", evaluate, "WaveTable");
    document.Connect(bank, "Value", bankEvaluate, "WaveTableBank");
    SetFloatPin(document, evaluate, "Input", 0.25f);
    SetFloatPin(document, bankEvaluate, "Input", 0.25f);
    document.Connect(evaluate, "Output", add, "A");
    document.Connect(bankEvaluate, "Output", add, "B");
    ValueOutput(document, add, "Out");
    REQUIRE(document.ready);
    uint32 waveTableTypes = 0;
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        if (type.type == "Sound.WaveTableGet" || type.type == "Sound.WaveTableEvaluate" ||
            type.type == "Sound.WaveTableBankEvaluate" || type.type == "Sound.WaveTableEnvelope" ||
            type.type == "Sound.WaveTableOscillator" || type.type == "Sound.WaveTablePlayer") {
            CHECK(type.category == "WaveTables");
            ++waveTableTypes;
        }
    }

    CHECK(waveTableTypes == 6);

    const Guid table[] = {FirstBank};
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, Span<const Guid>(table), diagnostics);
    REQUIRE(compiled);
    auto instance = SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{},
                                                  env.allocator, {}, RampBanks(env.allocator));
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(instance.Value()->Output(0)[0] == 2.0f);
}

// WaveTable Patch 출력 펼치기(3.57.47절 f10d·f10e1): Patch 안 bank 상수 → Get → 값 출력 Table,
// 바깥 Patch 호출의 Table → Evaluate(Input 0.25) → 출력(1)이다. Patch 안 bank도 바깥 표에 든다.
TEST(SoundGraphTools_WaveTablePatchOutput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument patch(env);
    const Guid constant = patch.Add("Sound.Constant.WaveTableBank", BankConstant(env, FirstBank));
    const Guid get = patch.Add("Sound.WaveTableGet");
    const Guid output = patch.Add("Sound.ValueOutput.WaveTable", OutputRecord(env, "Table"));
    patch.Connect(constant, "Value", get, "WaveTableBank");
    patch.Connect(get, "Out", output, "Value");
    REQUIRE(patch.ready);
    REQUIRE(
        nodegraph::CanonicalizeGraphDocument(patch.document, nullptr, env.names, env.allocator));
    SoundGraphPatchSources sources(env.allocator);
    REQUIRE(sources.Add(PatchAsset, "Tables", patch.document));

    SoundDocument document(env);
    SoundPatchProperties properties(env.objects.ObjectAllocator());
    properties.patch = AssetId{PatchAsset};
    SoundPatchPin pin(env.objects.ObjectAllocator());
    pin.type = static_cast<int32>(SoundPinType::WaveTable);
    REQUIRE(pin.name.TryAssign("Table"));
    REQUIRE(properties.outputs.TryPushBack(Move(pin)));
    const Guid call = document.Add("Sound.Patch", env.Save(properties));
    const Guid evaluate = document.Add("Sound.WaveTableEvaluate");
    document.Connect(call, "Table", evaluate, "WaveTable");
    SetFloatPin(document, evaluate, "Input", 0.25f);
    ValueOutput(document, evaluate, "Output");
    REQUIRE(document.ready);

    Array<Guid> banks(env.allocator);
    REQUIRE(CollectSoundGraphWaveTableBankIds(document.document, env.allocator, banks, &sources));
    REQUIRE(banks.Size() == 1);
    CHECK(banks[0] == FirstBank);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, banks.View(), diagnostics, &sources);
    REQUIRE(compiled);
    auto instance = SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{},
                                                  env.allocator, {}, RampBanks(env.allocator));
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(instance.Value()->Output(0)[0] == 1.0f);
}

// WaveTable Envelope 문서(3.57.47절 f10e2): OnPlay → Envelope(그래프 입력 Table [0.5, 0.5])의 Out →
// 출력이다(첫 블록은 시작 값 0.5).
TEST(SoundGraphTools_WaveTableEnvelope) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const float samples[] = {0.5f, 0.5f};
    const Guid table =
        document.Add("Sound.Input.WaveTable", TableInput(env, "Table", Span<const float>(samples)));
    const Guid onPlay = document.Add("Sound.OnPlay");
    const Guid envelope = document.Add("Sound.WaveTableEnvelope");
    document.Connect(table, "Value", envelope, "WaveTable");
    document.Connect(onPlay, "On Play", envelope, "Play");
    ValueOutput(document, envelope, "Out");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = CompileWith(document, {}, diagnostics);
    REQUIRE(compiled);
    auto instance =
        SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{}, env.allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(instance.Value()->Output(0)[0] == 0.5f);
}

// WaveTable Oscillator·Player 문서(3.57.47절 f10e3): OnPlay → Oscillator(그래프 입력 Table
// [0.25, 0.25]) → 출력(0.25), OnPlay → Player(bank 입력 — 표 [0, 1, 0, −1], 색인 1씩) → 출력(frame
// 1이 1)이다.
TEST(SoundGraphTools_WaveTableOscillatorAndPlayer) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    {
        SoundDocument document(env);
        const float samples[] = {0.25f, 0.25f};
        const Guid table = document.Add("Sound.Input.WaveTable",
                                        TableInput(env, "Table", Span<const float>(samples)));
        const Guid onPlay = document.Add("Sound.OnPlay");
        const Guid oscillator = document.Add("Sound.WaveTableOscillator");
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(table, "Value", oscillator, "WaveTable");
        document.Connect(onPlay, "On Play", oscillator, "Play");
        document.Connect(oscillator, "Out", output, "Out 0");
        REQUIRE(document.ready);
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = CompileWith(document, {}, diagnostics);
        REQUIRE(compiled);
        auto instance =
            SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{}, env.allocator);
        REQUIRE(instance);
        instance.Value()->RenderBlock();
        CHECK(instance.Value()->Output(0)[0] == 0.25f);
    }

    {
        SoundDocument document(env);
        const Guid bank =
            document.Add("Sound.Input.WaveTableBank", BankInput(env, "Bank", FirstBank));
        const Guid onPlay = document.Add("Sound.OnPlay");
        const Guid player = document.Add("Sound.WaveTablePlayer");
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(bank, "Value", player, "Bank");
        document.Connect(onPlay, "On Play", player, "Play");
        document.Connect(player, "Mono Out", output, "Out 0");
        REQUIRE(document.ready);
        const Guid table[] = {FirstBank};
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = CompileWith(document, Span<const Guid>(table), diagnostics);
        REQUIRE(compiled);
        auto instance = SoundGraphInstance::TryCreate(compiled.Value(), SoundNodeEnvironment{},
                                                      env.allocator, {}, RampBanks(env.allocator));
        REQUIRE(instance);
        instance.Value()->RenderBlock();
        CHECK(instance.Value()->Output(0)[1] == 1.0f);
        CHECK(instance.Value()->Output(0)[4] == 0.0f);
    }
}

} // namespace sound_graph_wave_table_compile_tests_file
