#include "SoundNodeList.h"

#include <Audio/ControlModulationMath.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphServices.h>

// 모듈레이션 노드다(Docs/Design/AudioSystem 3.57.44절 f7c — UE AudioModulation Get Modulator
// Value·Mix Modulators). 설정 ints는 프로그램 모듈레이터 칸 번호(ModulatorValue ints[0], Mix
// ints[0]·ints[1])와 매개변수 칸 번호(Mix ints[2])다(−1 = 없음). 칸은 인스턴스가 생성 때 환경
// modulation에 둔다. 칸이 없으면 값은 1이고 단위 변환이 없다(UE — 기본 매개변수).
namespace rocks::soundgraph::nodes {

namespace {

constexpr uint32 NormalizedPin = 0;
constexpr uint32 OutPin = 0;
constexpr uint32 FirstModulatorSetting = 0;
constexpr uint32 SecondModulatorSetting = 1;
constexpr uint32 MixParameterSetting = 2;

// 칸 번호의 모듈레이터 칸이다(없거나 범위 밖이면 null).
const SoundGraphModulatorCell* ModulatorCell(const SoundNodeEnvironment& environment,
                                             int32 slot) noexcept {
    const SoundGraphModulation* modulation = environment.modulation;
    if (modulation == nullptr || slot < 0 ||
        static_cast<uint32>(slot) >= modulation->modulatorCount) {
        return nullptr;
    }

    return &modulation->modulators[slot];
}

// 칸의 정규값이다(칸이 없으면 1).
float ModulatorValue(const SoundGraphModulatorCell* cell) noexcept {
    if (cell == nullptr) {
        return 1.0f;
    }

    const uint32 bits = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell->valueBits);
    float value = 1.0f;
    platform::MemoryCopy(&value, &bits, sizeof(value));
    return value;
}

Result<void> DescribeModulation(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Normalized", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddOutput("Out", SoundPinType::Float);
    return Result<void>::Success();
}

usize ModulationStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void InitModulation(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

// 블록 시작 값이다: Normalized면 그대로, 아니면 모듈레이터 매개변수의 단위 값(칸이 없으면 1).
void ExecuteModulatorValue(void*, const SoundNodeContext& context) noexcept {
    const SoundGraphModulatorCell* cell =
        ModulatorCell(*context.environment, context.settings->ints[FirstModulatorSetting]);
    const float value = ModulatorValue(cell);
    context.FloatOut(OutPin) = cell != nullptr && !context.BoolIn(NormalizedPin)
                                   ? audio::ControlNormalizedToUnit(cell->parameter, value)
                                   : value;
}

// 두 모듈레이터를 매개변수의 섞기 함수로 섞는다(매개변수가 없으면 곱 — 단위 변환 없음).
void ExecuteMixModulators(void*, const SoundNodeContext& context) noexcept {
    const SoundNodeEnvironment& environment = *context.environment;
    const float first =
        ModulatorValue(ModulatorCell(environment, context.settings->ints[FirstModulatorSetting]));
    const float second =
        ModulatorValue(ModulatorCell(environment, context.settings->ints[SecondModulatorSetting]));
    const int32 slot = context.settings->ints[MixParameterSetting];
    const SoundGraphModulation* modulation = environment.modulation;
    if (modulation == nullptr || slot < 0 ||
        static_cast<uint32>(slot) >= modulation->parameterCount) {
        context.FloatOut(OutPin) = first * second;
        return;
    }

    const audio::ControlParameterValues& parameter = modulation->parameters[slot];
    const float mixed = audio::MixControlValues(parameter.kind, first, second);
    context.FloatOut(OutPin) =
        context.BoolIn(NormalizedPin) ? mixed : audio::ControlNormalizedToUnit(parameter, mixed);
}

} // namespace

const SoundNodeType ModulatorValueNode{"Sound.ModulatorValue", 1,
                                       &DescribeModulation,    &ModulationStateBytes,
                                       &InitModulation,        &ExecuteModulatorValue,
                                       &CopySoundNodeState};

const SoundNodeType MixModulatorsNode{"Sound.MixModulators", 1,
                                      &DescribeModulation,   &ModulationStateBytes,
                                      &InitModulation,       &ExecuteMixModulators,
                                      &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
