#pragma once

#include <Audio/BeatClockMath.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Text/StringView.h>

// 박자 시계 공개 타입이다(Docs/Design/AudioSystem 3.52절 AU10a — UE Quartz 대응). 시계는 제어 쪽이
// mix frame 위에서 해석적으로 들고, 게임 스레드는 id로 명령을 보내고 결과·박자 이벤트를 다음 게임
// 프레임에 콜백으로 받는다.
//
// 사용 예:
//   BeatClockSettings settings;
//   settings.tempo = audio::BeatTempo::Bpm(120.0);
//   auto clock = audio.CreateBeatClock(scene, settings);
//   (void)audio.StartBeatClock(clock.Value());
//   audio::BeatBoundary bar;
//   bar.quantization = audio::BeatQuantization::Bar;
//   (void)audio.NotifyAtBeat(clock.Value(), bar, onBar);   // 다음 bar에 Started
namespace rocks {

// 상한이다(3.52.3절 — 넘으면 CapacityExceeded).
inline constexpr uint32 MaxBeatClocks = 32;
inline constexpr uint32 MaxBeatCommands = 256;
inline constexpr uint32 MaxBeatSubscriptions = 64;
// 묶음 하나가 싣는 박자 이벤트 상한이다(넘치면 순서를 지켜 다음 묶음으로 미룬다).
inline constexpr uint32 MaxBeatEventsPerBatch = 256;
// 시계 이름 byte 상한이다.
inline constexpr uint32 MaxBeatClockNameBytes = 64;

// 시계 id다. generation 0은 무효다(낡은 id의 명령은 아무 일도 하지 않고 조회는 NotFound).
struct BeatClockId {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }

    friend bool operator==(BeatClockId left, BeatClockId right) noexcept {
        return left.slot == right.slot && left.generation == right.generation;
    }
};

// 박자 명령 id다(quantized 명령 하나 — 이벤트가 이것을 싣는다).
struct BeatCommandId {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }

    friend bool operator==(BeatCommandId left, BeatCommandId right) noexcept {
        return left.slot == right.slot && left.generation == right.generation;
    }
};

// 메트로놈 구독 id다.
struct BeatSubscriptionId {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// 시계 설정이다(3.52.3절).
struct BeatClockSettings {
    // scene 안에서 유일한 이름이다(비면 이름 없음 — FindBeatClock으로 찾지 못한다). 엔진이 복사한다
    // (MaxBeatClockNameBytes 넘으면 InvalidArgument).
    StringView name;
    audio::BeatTempo tempo = audio::BeatTempo::Bpm(60.0);
    audio::BeatTimeSignature signature;
    // scene 일시정지에도 시계가 돈다(일시정지 메뉴 음악 — 비 UI 박자 재생은 그래도 미뤄진다).
    bool runWhilePaused = false;
};

enum class BeatClockRunState : uint8 {
    Stopped,
    Running,
    Paused
};

// 선행 통지 offset이다(UE FQuartzOffset — ms 또는 음표 길이 × 배수).
struct BeatOffset {
    double milliseconds = 0.0;
    audio::BeatQuantization note = audio::BeatQuantization::None;
    float noteMultiplier = 1.0f;
};

// 시계 조회 결과다(마지막 돌아온 묶음 기준 — 외삽 없음, 3.52.3절).
struct BeatClockInfo {
    BeatClockRunState state = BeatClockRunState::Stopped;
    double framesPerTick = 0.0;
    double beatsPerMinute = 0.0;
    audio::BeatTimeSignature signature;
    // 렌더 기준(CompletedMixFrame)과 들리는 추정(출력 링 소비 frame) transport다.
    uint64 renderMixFrame = 0;
    audio::BeatTransport renderTransport;
    uint64 audibleMixFrame = 0;
    audio::BeatTransport audibleTransport;
    // 들리는 추정 frame의 transport tick과 그 박자표 구간 기준 tick이다(위상 계산 — BeatPhase).
    double audibleTicks = 0.0;
    double anchorTicks = 0.0;
    double secondsSinceStart = 0.0;
};

// 명령 단계다(UE EQuartzCommandDelegateSubType + Rescheduled·Late).
enum class BeatCommandEventKind : uint8 {
    Queued,
    FailedToQueue,
    AboutToStart,
    Started,
    Canceled,
    Rescheduled
};

// 미룬 사유다(Rescheduled).
enum class BeatRescheduleReason : uint8 {
    None,
    NotReady,
    Late,
    Paused
};

struct BeatCommandEvent {
    BeatCommandId command;
    BeatClockId clock;
    BeatCommandEventKind kind = BeatCommandEventKind::Queued;
    BeatRescheduleReason reason = BeatRescheduleReason::None;
    // 기한(AboutToStart·Rescheduled는 새 기한) 또는 실제 시작 mix frame(Started)이다.
    uint64 mixFrame = 0;
    // 실제 시작이 처음 기한과 다르다(늦은 확정 — 3.52.4절).
    bool late = false;
};

// 메트로놈 이벤트다. revoked면 그 시계의 afterMixFrame 뒤로 이미 알린 경계가 tempo·박자표·transport
// 변경으로 무효다(다시 알린다 — 3.52.4절).
struct BeatMetronomeEvent {
    BeatSubscriptionId subscription;
    BeatClockId clock;
    audio::BeatQuantization duration = audio::BeatQuantization::Beat;
    audio::BeatTransport transport;
    // 경계 mix frame(렌더 기준)이다.
    uint64 mixFrame = 0;
    // 경계보다 앞서 알렸다(anticipation).
    bool anticipated = false;
    bool revoked = false;
    uint64 afterMixFrame = 0;
};

using BeatCommandCallback = Function<void(const BeatCommandEvent&)>;
using BeatMetronomeCallback = Function<void(const BeatMetronomeEvent&)>;

} // namespace rocks
