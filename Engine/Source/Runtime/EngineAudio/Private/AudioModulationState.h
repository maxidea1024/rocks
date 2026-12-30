#pragma once

#include "AudioModulationTypes.h"

#include <Core/Containers/Array.h>
#include <EngineAudio/AudioEngineSubsystem.h>

// 모듈레이션 게임 쪽 표다(Docs/Design/AudioSystem 3.53.6절 AU10b3). 켜진 믹스(IsControlMixActive·
// 상한), 전역 버스 값, 살려 둔 모듈레이터 수, 지난 묶음의 조회 값을 든다. 게임 스레드만 쓴다.
namespace rocks {

struct AudioEngineSubsystem::ModulationState {
    explicit ModulationState(Allocator& allocator) noexcept
        : values(allocator), names(allocator), profileSaves(allocator) {
    }

    struct ActiveMix {
        bool live = false;
        uint64 key = 0;
        uint64 activation = 0;
        ControlMixRef data;
    };

    struct GlobalValue {
        bool live = false;
        uint64 busKey = 0;
    };

    struct Retained {
        uint64 key = 0;
        uint32 count = 0;
    };

    // 제어 쪽 답을 기다리는 프로필 저장이다(3.65.3절). 청한 순서대로 끝낸다.
    struct ProfileSave {
        uint64 request = 0;
        ControlMixRef mix;
        uint32 index = 0;
        ControlMixProfileCallback callback;
        bool answered = false;
        engine_audio_detail::ModulationMixCapture capture;
    };

    ActiveMix mixes[engine_audio_detail::MaxControlMixes];
    GlobalValue globals[engine_audio_detail::MaxGlobalBusValues];
    Retained retained[engine_audio_detail::MaxRetainedModulators];
    // 스냅숏을 바꿔 둔 모듈레이터 키다(0 = 빈 칸).
    uint64 overrides[engine_audio_detail::MaxModulatorOverrides] = {};
    // 지난 묶음의 조회 값이다(키 순서 아님 — 칸 순서).
    Array<engine_audio_detail::ModulationValueRecord> values;
    // 진단 이름·종류용 스냅숏(키마다 최신 — 조회 값에 없는 키는 묶음마다 뺀다)이다.
    Array<ControlModulatorRef> names;
    Array<ProfileSave> profileSaves;
    uint64 nextProfileSave = 1;
    uint64 nextActivation = 1;
    // 실은 명령 수와 제어 쪽이 적용해 돌려준 명령 수다(같으면 밀린 것이 없다).
    uint64 pushedCommands = 0;
    uint64 appliedCommands = 0;
};

} // namespace rocks
