#pragma once

#include "AudioBeatScheduler.h"

#include <Core/Containers/Array.h>
#include <EngineAudio/AudioEngineSubsystem.h>

// 박자 시계 게임 쪽 표다(Docs/Design/AudioSystem 3.52.3절 AU10a2). 시계 id·이름·마지막 스냅숏,
// 대기 명령 콜백, 메트로놈 구독 콜백을 든다. 게임 스레드만 쓴다.
namespace rocks {

struct AudioEngineSubsystem::BeatState {
    explicit BeatState(Allocator& allocator) noexcept : delivering(allocator) {
    }

    struct Clock {
        bool live = false;
        uint32 generation = 0;
        AudioSceneId scene;
        char name[MaxBeatClockNameBytes] = {};
        uint32 nameBytes = 0;
        // 만든 때의 tempo·박자표(묶음이 아직 오지 않았을 때 조회 기본값)다.
        double framesPerTick = 0.0;
        audio::BeatTimeSignature signature;
        engine_audio_detail::BeatClockSnapshot snapshot;
        bool haveSnapshot = false;
        uint64 snapshotNanoseconds = 0;
    };

    struct Command {
        bool live = false;
        uint32 generation = 0;
        BeatClockId clock;
        BeatCommandCallback callback;
    };

    struct Subscription {
        bool live = false;
        uint32 generation = 0;
        BeatClockId clock;
        BeatMetronomeCallback callback;
    };

    Clock clocks[MaxBeatClocks];
    Command commands[MaxBeatCommands];
    Subscription subscriptions[MaxBeatSubscriptions];
    Array<engine_audio_detail::BeatEventRecord> delivering;
};

} // namespace rocks
