#include <Audio/ControlModulationMath.h>
#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7c 모듈레이션 노드 시험이다(Docs/Design/AudioSystem 3.57.44절): 빌더 모듈레이터·매개변수
// 칸(한도 초과 TooManyModulators), 직렬화 왕복, Modulator Value(정규값·단위 값·칸 없음 1), Mix
// Modulators(매개변수 없으면 곱, 있으면 그 종류의 섞기·단위 변환), 칸 값 갱신, 서비스 없음은 1.
namespace sound_graph_modulation_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr float FirstValue = 0.5f;
constexpr float SecondValue = 0.25f;
constexpr float UpdatedValue = 0.75f;
constexpr int32 NoSlot = -1;

// 값 출력 번호다(ModulatedGraph의 AddValueOutput 순서).
enum Output : uint32 {
    Normalized,
    Unit,
    Missing,
    Product,
    HighPassMix,
    VolumeMix
};

SoundNodeSettings ModulatorSettings(int32 slot) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = slot;
    return settings;
}

SoundNodeSettings MixSettings(int32 first, int32 second, int32 parameter) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = first;
    settings.ints[1] = second;
    settings.ints[2] = parameter;
    return settings;
}

// 노드 하나를 값 출력에 잇는다(normalized 거짓이면 Normalized 핀을 끈다).
bool AddModulated(SoundGraphBuilder& builder, StringView runtimeId,
                  const SoundNodeSettings& settings, StringView output, bool normalized) noexcept {
    auto node = builder.AddNode(runtimeId, settings);
    auto out = builder.AddValueOutput(output, SoundPinType::Float);
    return node && out &&
           builder.SetDefault(node.Value(), 0, SoundValue::Bool(normalized)).IsOk() &&
           builder.ConnectValueOutput(out.Value(), node.Value(), 0).IsOk();
}

// 모듈레이터 칸 둘·매개변수 칸 둘(0 HighPass, 1 Volume)과 Output 순서의 값 출력이다.
SharedPtr<const SoundGraphProgram> ModulatedGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const bool slots = builder.AddModulatorSlot().IsOk() && builder.AddModulatorSlot().IsOk() &&
                       builder.AddModulationParameterSlot().IsOk() &&
                       builder.AddModulationParameterSlot().IsOk();
    auto oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{});
    const bool ok =
        slots && oscillator &&
        AddModulated(builder, "Sound.ModulatorValue", ModulatorSettings(0), "Normalized", true) &&
        AddModulated(builder, "Sound.ModulatorValue", ModulatorSettings(0), "Unit", false) &&
        AddModulated(builder, "Sound.ModulatorValue", ModulatorSettings(NoSlot), "Missing",
                     false) &&
        AddModulated(builder, "Sound.MixModulators", MixSettings(0, 1, NoSlot), "Product", false) &&
        AddModulated(builder, "Sound.MixModulators", MixSettings(0, 1, 0), "HighPass", true) &&
        AddModulated(builder, "Sound.MixModulators", MixSettings(0, 1, 1), "Volume", false) &&
        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
        builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph modulation test graph was not built");
    }

    return built.Value();
}

void SetCell(SoundGraphModulatorCell& cell, float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(value));
    platform::AtomicStore<platform::MemoryOrder::Release>(&cell.valueBits, bits);
}

float OutputOf(const SoundGraphInstance& instance, Output output) noexcept {
    return *static_cast<const float*>(instance.ValueOutput(output));
}

} // namespace

// 칸은 번호 순서로 늘고 한도를 넘으면 TooManyModulators다. 직렬화 왕복이 칸 수를 지킨다.
TEST(SoundGraph_ModulationSlots) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        for (uint32 index = 0; index < MaxSoundGraphModulators; ++index) {
            auto added = builder.AddModulatorSlot();
            REQUIRE(added);
            CHECK(added.Value() == index);
        }

        CHECK(!builder.AddModulatorSlot());
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TooManyModulators);
    }

    {
        SoundGraphBuilder builder(allocator);
        for (uint32 index = 0; index < MaxSoundGraphModulationParameters; ++index) {
            REQUIRE(builder.AddModulationParameterSlot());
        }

        CHECK(!builder.AddModulationParameterSlot());
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TooManyModulators);
    }

    const SharedPtr<const SoundGraphProgram> original = ModulatedGraph(allocator);
    CHECK(original->ModulatorSlots() == 2);
    CHECK(original->ModulationParameterSlots() == 2);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator);
    REQUIRE(read);
    CHECK(read.Value()->ModulatorSlots() == 2);
    CHECK(read.Value()->ModulationParameterSlots() == 2);
}

// 칸 값: 정규값 그대로, Normalized 거짓은 모듈레이터 매개변수의 단위 값, 칸 없음 1, Mix는
// 매개변수가 없으면 곱(단위 변환 없음), 있으면 그 종류의 섞기와 단위 변환이다. 칸을 고치면 다음
// 블록에 보인다.
TEST(SoundGraph_ModulatorNodes) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = ModulatedGraph(allocator);
    auto modulation = SharedPtr<SoundGraphModulation>::TryMake(allocator);
    REQUIRE(modulation);
    SoundGraphModulation& cells = *modulation.Value();
    const audio::ControlParameterValues volume =
        audio::DefaultControlParameter(audio::ControlParameterKind::Volume);
    cells.modulatorCount = 2;
    cells.modulators[0].parameter = volume;
    SetCell(cells.modulators[0], FirstValue);
    SetCell(cells.modulators[1], SecondValue);
    cells.parameterCount = 2;
    cells.parameters[0] = audio::DefaultControlParameter(audio::ControlParameterKind::HighPass);
    cells.parameters[1] = volume;
    SoundGraphServices services;
    services.modulation = modulation.Value();
    SoundNodeEnvironment environment;
    environment.services = &services;
    auto instance = SoundGraphInstance::TryCreate(program, environment, allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    const float unit = audio::ControlNormalizedToUnit(volume, FirstValue);
    CHECK(unit != FirstValue);
    CHECK(OutputOf(*instance.Value(), Normalized) == FirstValue);
    CHECK(OutputOf(*instance.Value(), Unit) == unit);
    CHECK(OutputOf(*instance.Value(), Missing) == 1.0f);
    CHECK(OutputOf(*instance.Value(), Product) == FirstValue * SecondValue);
    CHECK(OutputOf(*instance.Value(), HighPassMix) ==
          audio::MixControlValues(audio::ControlParameterKind::HighPass, FirstValue, SecondValue));
    CHECK(OutputOf(*instance.Value(), VolumeMix) ==
          audio::ControlNormalizedToUnit(volume, FirstValue * SecondValue));

    SetCell(cells.modulators[0], UpdatedValue);
    instance.Value()->RenderBlock();
    CHECK(OutputOf(*instance.Value(), Normalized) == UpdatedValue);
}

// 서비스가 없으면(미리 듣기·하네스) 모든 모듈레이터가 1이고 단위 변환·섞기 매개변수도 없다.
TEST(SoundGraph_ModulationWithoutServices) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = ModulatedGraph(allocator);
    auto instance = SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(OutputOf(*instance.Value(), Normalized) == 1.0f);
    CHECK(OutputOf(*instance.Value(), Unit) == 1.0f);
    CHECK(OutputOf(*instance.Value(), Product) == 1.0f);
    CHECK(OutputOf(*instance.Value(), VolumeMix) == 1.0f);
}

} // namespace sound_graph_modulation_tests_file
