#pragma once

#include <AudioAssets/Modulation/ControlModulatorData.h>

// 제어 버스 믹스 스냅숏이다(Docs/Design/AudioSystem 3.53.2절, UE USoundControlBusMix). 게임
// 스레드의 ControlMix::MakeRef가 만들고 활성화 API가 싣는다.
namespace rocks {

// 단계 하나다(UE FSoundControlBusMixStage — 목표는 정규화 값).
struct ControlMixStageValue {
    // 대상 버스다(Bus 종류).
    ControlModulatorRef bus;
    float value = 1.0f;
    float attackSeconds = DefaultControlMixFadeSeconds;
    float releaseSeconds = DefaultControlMixFadeSeconds;
};

struct ControlMixData {
    // 믹스 객체의 AudioObjectKey다(0이 아니다).
    uint64 key = 0;
    // 믹스 에셋이다(진단이 에셋을 연다. 실행 중에 만든 것이면 null).
    AssetId asset;
    uint64 serial = 0;
    uint32 nameBytes = 0;
    char name[MaxControlNameBytes] = {};
    // 초(음수 = 무한, attack 포함·release 제외, 0 = 켜자마자 끔)다.
    float durationSeconds = -1.0f;
    bool retriggerOnActivation = false;
    uint32 stageCount = 0;
    ControlMixStageValue stages[MaxControlMixStages];

    StringView Name() const noexcept {
        return StringView(name, nameBytes);
    }
};

using ControlMixRef = SharedPtr<const ControlMixData>;

// 값 검사다: 키 0, 단계 버스 null·Bus 아님·같은 버스 둘, 비유한 값, 시간 음수(InvalidArgument —
// 단계 수 초과는 CapacityExceeded).
ROCKS_AUDIOASSETS_API Result<void> ValidateControlMixData(const ControlMixData& data) noexcept;

} // namespace rocks
