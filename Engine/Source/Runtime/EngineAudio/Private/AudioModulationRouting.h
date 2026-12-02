#pragma once

#include <Audio/ControlModulationMath.h>
#include <AudioAssets/Modulation/SoundModulationData.h>

// 재생 모듈레이션 routing 해석이다(Docs/Design/AudioSystem 3.53.4절 표, UE
// FWaveInstance::CalculateInheritedModulationSettingsAndValue — Audio.cpp:241–371). 재생 층(없으면
// Inherit)·사운드 층·분류 층(잎 — 없으면 매개변수 기본)으로 대상 하나의 기본 단위 값과 모듈레이터
// 합집합을 정한다. 순수 함수라 시험이 직접 부른다.
namespace rocks::engine_audio_detail {

struct ModulationRoutingResult {
    float baseUnit = 0.0f;
    ControlModulatorList modulators;
    // 합집합이 MaxDestinationModulators를 넘어 뺀 수다.
    uint64 dropped = 0;
};

ROCKS_ENGINEAUDIO_API ModulationRoutingResult ResolveModulationRouting(
    const SoundModulationDestinationValue* playback, const SoundModulationDestinationValue& sound,
    const SoundModulationDestinationValue* category,
    audio::ControlDestination destination) noexcept;

} // namespace rocks::engine_audio_detail
