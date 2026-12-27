#pragma once

#include <Audio/ControlModulationMath.h>
#include <AudioAssets/Modulation/ControlMixData.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Base/NumericLimits.h>

// 모듈레이션 제어 명령·반환 기록이다(Docs/Design/AudioSystem 3.53.5·3.53.6절 AU10b3). 게임 쪽 API가
// 명령을 묶음에 싣고, 제어 쪽 ModulationSystem이 적용한 뒤 값·믹스 끝 통지를 묶음에 돌려준다.
namespace rocks::engine_audio_detail {

// 제어 쪽 모듈레이터 칸 수다(3.53.5절).
inline constexpr uint32 MaxControlModulators = 512;
// 자산 믹스 칸 수와 전역 버스 값(버스마다 내부 믹스 하나) 칸 수다.
inline constexpr uint32 MaxControlMixes = 128;
inline constexpr uint32 MaxGlobalBusValues = 64;
// 대상 없이 살려 두는 모듈레이터 수다(RetainControlModulator).
inline constexpr uint32 MaxRetainedModulators = 64;
// 스냅숏을 바꿔 두는 모듈레이터 수다(OverrideControlModulator).
inline constexpr uint32 MaxModulatorOverrides = 64;
// 묶음 하나의 모듈레이션 명령 수다.
inline constexpr uint32 MaxModulationCommandsPerBatch = 128;
// 제어 쪽에 믹스의 지금 값을 청해 두고 기다리는 수의 상한이다(SaveControlMixProfile).
inline constexpr uint32 MaxMixCaptures = 16;
// 한 갱신의 dt 상한(초 — hitch 뒤 한 번에 뛰지 않게)이다.
inline constexpr double MaxModulationStepSeconds = 0.1;
inline constexpr uint32 InvalidModulatorEntry = NumericLimits<uint32>::Max();

enum class ModulationCommandType : uint8 {
    ActivateMix,
    DeactivateMix,
    DeactivateAllMixes,
    SoloMix,
    UpdateMix,
    SetMixStages,
    SetMixByFilter,
    SetGlobalBusValue,
    ClearGlobalBusValue,
    ClearAllGlobalBusValues,
    Retain,
    Release,
    UpdateModulator,
    OverrideModulator,
    ClearModulatorOverride,
    CaptureMix
};

// SetMixStages의 단계 하나다(버스 키·목표·attack·release).
struct ModulationStageUpdate {
    uint64 busKey = 0;
    float value = 1.0f;
    float attackSeconds = DefaultControlMixFadeSeconds;
    float releaseSeconds = DefaultControlMixFadeSeconds;
};

struct ModulationCommand {
    ModulationCommandType type = ModulationCommandType::ActivateMix;
    // ActivateMix·SoloMix·UpdateMix·CaptureMix의 믹스다.
    ControlMixRef mix;
    // SetGlobalBusValue의 버스, Retain·UpdateModulator·OverrideModulator의 모듈레이터다.
    ControlModulatorRef modulator;
    // DeactivateMix·SetMixStages·SetMixByFilter의 믹스 키, ClearGlobalBusValue의 버스 키, Release·
    // ClearModulatorOverride의 모듈레이터 키다.
    uint64 key = 0;
    // 게임 쪽 활성화 번호다(믹스 끝 통지가 같은 활성화의 것인지 가린다). CaptureMix는 요청
    // 번호다(답이 같은 번호로 온다).
    uint64 activation = 0;
    float value = 1.0f;
    float fadeSeconds = -1.0f;
    bool hasDuration = false;
    float durationSeconds = -1.0f;
    uint32 stageCount = 0;
    ModulationStageUpdate stages[MaxControlMixStages];
    // SetMixByFilter 필터다(빈 address = address 조건 없음, parameterKey 0 = 조건 없음).
    uint32 addressBytes = 0;
    char address[MaxControlAddressBytes] = {};
    uint64 parameterKey = 0;
    bool hasParameterKind = false;
    audio::ControlParameterKind parameterKind = audio::ControlParameterKind::Linear;
};

// 묶음 반환 값 하나다(조회 표 — 버스(bypass 포함)·생성기·bypass 아닌 patch, 3.53.5절). 참조를 싣지
// 않는다(묶음마다 원자 증감을 피한다 — 이름은 ModulationNameRecord로 한 번만 보낸다).
struct ModulationValueRecord {
    uint64 key = 0;
    float value = 1.0f;
};

// 칸이 생기거나 설정이 바뀐 모듈레이터의 스냅숏이다(진단 이름·종류 — 게임 쪽이 키로 쥔다).
struct ModulationNameRecord {
    ControlModulatorRef modulator;
};

// 자산 믹스 하나가 스스로(duration·release 끝) 사라졌다는 통지다.
struct ModulationMixEnded {
    uint64 key = 0;
    uint64 activation = 0;
};

// 제어 쪽이 읽은 믹스 단계 하나다(CaptureMix — 3.65.3절). 필터와 단계 갱신으로 바꾼 값이다.
struct ModulationMixCaptureStage {
    // 실행 중에 만든 버스면 null이다.
    AssetId bus{};
    float value = 1.0f;
    float attackSeconds = DefaultControlMixFadeSeconds;
    float releaseSeconds = DefaultControlMixFadeSeconds;
};

// CaptureMix의 답이다.
struct ModulationMixCapture {
    uint64 request = 0;
    // 믹스가 켜져 있었는지다. 꺼졌거나 꺼지는 중이면 거짓이고 단계가 없다.
    bool active = false;
    uint32 stageCount = 0;
    ModulationMixCaptureStage stages[MaxControlMixStages];
};

// 묶음마다 게임 쪽이 읽어 넘기는 CVar 값이다(3.53.7절).
struct ModulationSettings {
    bool enabled = true;
    bool forceClamp = false;
    // 0 끔, 1 one-shot만, 2 모두(UE au.Concurrency.IncludeVolumeModulation).
    uint8 includeVolumeInConcurrency = 0;
};

} // namespace rocks::engine_audio_detail
