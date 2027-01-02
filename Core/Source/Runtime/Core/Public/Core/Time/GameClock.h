#pragma once

#include <Core/Result.h>
#include <Platform/PlatformMath.h>

// 게임 시계와 프레임 스텝 계획이다(엔진 구현 계획 8.3절의 StepPlanner). 한 프레임의 실제 경과
// 시간을 받아 가변 Update에 쓸 게임 delta와 고정 Update를 몇 번 실행할지 계산한다. OS 시계를 읽지
// 않는 순수 값 계산이므로 테스트에서 임의 delta로 재현할 수 있다. 실제 경과 시간은 호출자가
// platform::MonotonicNanoseconds로 측정해 넘긴다.
//
// 사용 예:
//   GameClock clock;
//   if (!clock.SetPolicy({.fixedStepSeconds = 1.0 / 60.0, .maxFrameDeltaSeconds = 0.25,
//                         .maxSubsteps = 8})) { ... }
//   auto plan = clock.Advance(measuredSeconds);
//   if (!plan) { ... }                        // 음수·NaN 입력
//   for (uint32 step = 0; step < plan.Value().fixedSteps; ++step) {
//       FixedUpdate(plan.Value().fixedStepSeconds);
//   }
//   Update(plan.Value().deltaSeconds);         // pause면 0
//   Render(plan.Value().interpolationAlpha);   // 이전·현재 고정 상태 보간 비율
//
// 시간 도메인:
// - 실제 시간(real): 측정값 그대로. 통계용이다.
// - unscaled: maxFrameDeltaSeconds로 자른 실제 시간. pause·scale과 무관하게 흐르며
//   UI·timeout에 쓴다.
// - 게임 시간(game): Clamp(unscaled, 게임 프레임 시간 범위) × timeScale, pause면 0. 가변
//   Update와 고정 accumulator가 같은 값을 쓰므로 scale·pause를 두 번 적용하지 않는다. 고정
//   accumulator만 여기에 SetFixedAccumulationScale의 배율을 더 곱한다(기본 1).
// - 고정 시간: 정수 스텝 번호 × fixedStepSeconds. 누적 덧셈 오차가 쌓이지 않는다.
//
// 스레드: 동기화하지 않는 값 타입이다. 한 스레드(보통 게임 스레드)에서만 변경한다.
namespace rocks {

// 스텝 계획 정책이다. 기본값은 60Hz 고정 스텝, 프레임당 실제 delta 최대 0.25초, 고정 스텝 최대
// 8회다.
struct TimeStepPolicy {
    // 고정 Update 한 번의 길이(초). [MinFixedStepSeconds, 1] 범위여야 한다.
    double fixedStepSeconds = 1.0 / 60.0;
    // 한 프레임에서 인정하는 실제 delta 상한(초). 디버거 정지·로딩 같은 긴 정지를 한 번에 따라잡지
    // 않게 한다. (0, MaxFrameDeltaSeconds] 범위여야 한다.
    double maxFrameDeltaSeconds = 0.25;
    // 한 프레임의 고정 스텝 실행 상한. [1, MaxSubsteps] 범위여야 한다. 넘는 누적 시간은 버리고
    // 보고한다.
    uint32 maxSubsteps = 8;

    // 고정 스텝 하한(10µs)이다. 이보다 작으면 누적 감산이 부동소수점 반올림으로 진척하지 않을 수
    // 있다.
    static constexpr double MinFixedStepSeconds = 1.0e-5;
    // 프레임당 고정 스텝 상한의 최댓값이다. 한 프레임이 무한정 길어지는 설정을 막는다.
    static constexpr uint32 MaxSubsteps = 1024;
    // 프레임 delta 상한의 최댓값(초)이다. 배율과 곱해도 유한한 범위에 머물게 한다.
    static constexpr double MaxFrameDeltaSeconds = 60.0;
};

// Advance 한 번의 결과다. 모든 시간은 초 단위다.
struct StepPlan {
    // 호출자가 측정해 넘긴 실제 경과 시간이다.
    double realDeltaSeconds = 0.0;
    // maxFrameDeltaSeconds로 자른 실제 시간이다. pause·scale을 적용하지 않는다.
    double unscaledDeltaSeconds = 0.0;
    // 가변 Update에 넘길 게임 delta다. pause면 0이다.
    double deltaSeconds = 0.0;
    // 이번 프레임에 실행할 고정 스텝 수다(maxSubsteps 이하).
    uint32 fixedSteps = 0;
    // 고정 스텝 한 번의 길이다(정책 값).
    double fixedStepSeconds = 0.0;
    // 고정 스텝 실행 후 남은 누적 / fixedStepSeconds. [0, 1) 범위의 렌더 보간 비율이다.
    double interpolationAlpha = 0.0;
    // 프레임 상한으로 잘라낸 실제 시간이다(realDelta - unscaledDelta).
    double clampedSeconds = 0.0;
    // maxSubsteps를 넘어 버린 누적 시간이다(누적 배율을 곱한 값). 0이 아니면 시뮬레이션이 실제보다
    // 느리게 진행했다.
    double droppedSeconds = 0.0;
    // 이 계획의 프레임 번호다. 첫 Advance가 1이다.
    uint64 frameIndex = 0;
    // 이 계획의 첫 고정 스텝 번호다. fixedSteps가 0이면 다음에 실행할 번호다. 첫 스텝이 0이다.
    uint64 firstFixedStepIndex = 0;
    // pause 중 RequestSingleStep을 소비한 디버그 단일 스텝 프레임이다. 이 프레임은 게임 pause와
    // 디버그 pause를 모두 무시하고 pause가 아닌 것처럼 실행한다(일반 게임플레이 Tick도 돈다).
    // deltaSeconds는 요청한 디버그 delta다.
    bool singleStep = false;
};

// 한 시간 도메인(엔진 전체 또는 World 하나)의 게임 시계다. pause와 timeScale은 서로 독립 상태라서
// pause를 풀면 직전 scale이 그대로 적용된다. 상태 변경은 다음 Advance부터 반영된다(프레임 경계).
//
// pause는 세 상태다(엔진 런타임 5.1절). 게임이 스스로 거는 게임 pause(SetPaused), 에디터·디버거가
// 거는 디버그 pause(SetDebugPaused), 접속한 서버가 멈춰 있는 네트워크 pause(SetNetPaused)는 서로의
// 값을 바꾸지 않으며, 하나라도 켜져 있으면 멈춘다(IsPaused). 그래서 에디터가 Pause 뒤 Resume해도
// 게임이 건 pause는 남는다.
class ROCKS_CORE_API GameClock {
public:
    GameClock() noexcept = default;

    // 정책을 바꾼다. 검증에 실패하면 InvalidArgument이며 기존 정책을 유지한다. 고정 스텝 길이가
    // 바뀌면 남은 누적을 0으로 비워 새 길이로 다시 시작한다(이전 길이 기준의 보간 비율은 의미가
    // 없다).
    Result<void> SetPolicy(const TimeStepPolicy& policy) noexcept;

    const TimeStepPolicy& Policy() const noexcept {
        return policy_;
    }

    // 실제 경과 시간을 받아 이번 프레임의 계획을 만들고 시계를 진행한다. 음수·NaN·무한대는
    // InvalidArgument이며 상태를 바꾸지 않는다. 0은 허용한다(같은 시각에 두 번 호출).
    Result<StepPlan> Advance(double realDeltaSeconds) noexcept;

    // pause 상태(어느 쪽이든)에서 디버그 단일 스텝을 요청한다. 다음 Advance가 이를
    // 소비해 pause를 모두 무시하고 고정 스텝 정확히 한 번(fixedSteps = 1)과 가변 delta =
    // debugDeltaSeconds(생략하면 fixedStepSeconds)를 계획하고 singleStep을 세운다. pause 상태는
    // 바꾸지 않으므로 그다음 Advance는 다시 멈춘다. 실제·unscaled 시간은 측정값 그대로 흐르고 고정
    // 누적은 바뀌지 않는다. 같은 프레임의 중복 요청은 마지막 delta로 덮는다. IsPaused가 거짓이거나
    // delta가 음수·비유한 값이면 InvalidArgument다.
    Result<void> RequestSingleStep() noexcept;
    Result<void> RequestSingleStep(double debugDeltaSeconds) noexcept;

    // 시간 배율이다. [0, MaxTimeScale] 범위의 유한한 값만 허용하며 그 외는 InvalidArgument다. 0은
    // 게임 시간을 멈추지만 pause와는 별개 상태다: IsPaused는 false로 남고, 단일 스텝 요청은
    // 거부되며, World의 "pause 중 실행" Tick도 돌지 않는다. 정지에는 SetPaused(게임)·
    // SetDebugPaused(디버그)를 쓴다.
    // 역재생은 seek 경로를 쓴다.
    Result<void> SetTimeScale(double scale) noexcept;

    // 시간 배율 상한이다. 큰 배율은 고정 스텝 상한에 걸려 대부분 버려지므로 의미가 없다.
    static constexpr double MaxTimeScale = 1000.0;

    // 게임 프레임 시간 범위(초 — UE Min/MaxUndilatedFrameTime·FixupDeltaSeconds, Docs/Design/
    // WorldSettings 3.4.5절)를 정한다. 다음 Advance부터 게임 delta는
    // ClampGameFrameSeconds(unscaled delta) × timeScale이다.
    // 0 delta도 min으로 올라간다. unscaled·실제 delta와 디버그 단일 스텝 delta는 자르지 않는다.
    // 기본 범위 [0, +∞)는 자르지 않음이고 SetGameFrameTimeRange(0, +∞)가 되돌린다. World는 유효
    // WorldSettings 값을 다시 읽을 때마다 넣는다.
    //
    // 사용 예:
    //   (void)clock.SetGameFrameTimeRange(0.0005, 0.4);   // 한 프레임 0.5 ms–0.4초
    //
    // 오류: minSeconds가 비유한·음수·MaxGameFrameMinSeconds 초과, maxSeconds가 NaN·음수면
    // InvalidArgument이고 범위는 그대로다(maxSeconds +∞ 허용).
    Result<void> SetGameFrameTimeRange(double minSeconds, double maxSeconds) noexcept;

    // 게임 프레임 시간 최소의 상한(초)이다. 자른 게임 delta가 이 값 × MaxTimeScale을 넘지 않는다.
    static constexpr double MaxGameFrameMinSeconds = TimeStepPolicy::MaxFrameDeltaSeconds;

    // unscaled 프레임 시간을 게임 프레임 시간 범위로 자른다(UE 5.8 FMath::Clamp = Max(Min(x, max),
    // min) — min > max면 늘 min). Advance가 게임 delta에 쓰고, 같은 값이 필요한 쪽(렌더 view의
    // delta — pause 중에도 흐름)도 쓴다. 예: const double frame =
    // clock.ClampGameFrameSeconds(plan.unscaledDeltaSeconds);
    double ClampGameFrameSeconds(double unscaledSeconds) const noexcept {
        const double capped =
            unscaledSeconds < maxGameFrameSeconds_ ? unscaledSeconds : maxGameFrameSeconds_;
        return minGameFrameSeconds_ < capped ? capped : minGameFrameSeconds_;
    }

    // 게임 프레임 시간 최소(초)다. 기본 0이다.
    double MinGameFrameSeconds() const noexcept {
        return minGameFrameSeconds_;
    }

    // +∞면 자르지 않는다.
    double MaxGameFrameSeconds() const noexcept {
        return maxGameFrameSeconds_;
    }

    double TimeScale() const noexcept {
        return timeScale_;
    }

    // 게임 pause를 바꾼다. 게임 코드·스크립트가 쓴다(UE UGameplayStatics::SetGamePaused 대응).
    // 디버그 pause는 그대로 둔다. 풀어서 pause가 모두 꺼지면 대기 중인 단일 스텝 요청은 버린다 —
    // 다른 pause가 남아 있으면 요청도 남는다.
    void SetPaused(bool paused) noexcept {
        gamePaused_ = paused;
        DropSingleStepWhenRunning();
    }

    // 디버그 pause를 바꾼다. 에디터 Tryout의 Pause·Resume과 디버거만 쓴다(UE
    // UWorld::bDebugPauseExecution 대응). 게임 pause는 그대로 둔다. 풀어서 pause가 모두 꺼지면
    // 대기 중인 단일 스텝 요청은 버린다.
    //
    // 사용 예(에디터 Resume — 게임이 스스로 건 pause는 남는다):
    //   clock.SetDebugPaused(false);
    //   if (clock.IsPaused()) { ... }   // 게임 pause가 켜져 있으면 여전히 참
    void SetDebugPaused(bool paused) noexcept {
        debugPaused_ = paused;
        DropSingleStepWhenRunning();
    }

    // 네트워크 pause를 바꾼다. 네트워크 클라이언트가 서버의 멈춤을 따라갈 때만 쓴다
    // (Docs/Design/EngineRuntime 44.1절). 게임 pause와 디버그 pause는 그대로 둔다.
    //
    // 사용 예(서버가 다시 도는 것을 들었다):
    //   world.Clock().SetNetPaused(false);
    void SetNetPaused(bool paused) noexcept {
        netPaused_ = paused;
        DropSingleStepWhenRunning();
    }

    // 고정 스텝이 쌓이는 빠르기다(Docs/Design/EngineRuntime 44.1절). 스텝의 길이와 가변 delta, 게임
    // 시간은 그대로이고 스텝이 도는 잦기만 바뀐다. 네트워크 클라이언트가 서버의 tick을 따라가는 데
    // 쓴다. 게임의 느린 화면에는 SetTimeScale을 쓴다. 단일 스텝과 SetPolicy는 이 값을 보지도
    // 바꾸지도 않는다.
    //
    // 사용 예:
    //   (void)clock.SetFixedAccumulationScale(1.02);   // 스텝이 2% 자주 돈다
    //
    // 오류: [MinFixedAccumulationScale, MaxFixedAccumulationScale] 밖이거나 NaN이면
    // InvalidArgument고 값은 그대로다.
    Result<void> SetFixedAccumulationScale(double scale) noexcept;

    static constexpr double MinFixedAccumulationScale = 0.9;
    static constexpr double MaxFixedAccumulationScale = 1.1;

    double FixedAccumulationScale() const noexcept {
        return fixedAccumulationScale_;
    }

    // 켜면 가변 Update는 그대로 돌고 고정 스텝만 쌓이지 않는다. 남은 누적과 보간 비율은 그대로라
    // 풀면 이어서 쌓인다. 게임 전체를 멈추려면 SetPaused를 쓴다. 디버그 단일 스텝은 이것을 보지
    // 않고 한 번 돈다.
    void SetFixedAccumulationHeld(bool held) noexcept {
        fixedAccumulationHeld_ = held;
    }

    bool IsFixedAccumulationHeld() const noexcept {
        return fixedAccumulationHeld_;
    }

    // 실제로 멈췄는가다(셋 중 하나라도 켜져 있다). 게임 delta 0과 World의 "pause 중 실행"
    // Tick은 이 값을 따른다.
    bool IsPaused() const noexcept {
        return gamePaused_ || debugPaused_ || netPaused_;
    }

    // 게임 pause만 본다. UE UGameplayStatics::IsGamePaused는 이름과 달리 실제 정지(디버그 pause
    // 포함)를 돌려준다 — 그 대응은 IsPaused다.
    bool IsGamePaused() const noexcept {
        return gamePaused_;
    }

    // 디버그 pause만 본다.
    bool IsDebugPaused() const noexcept {
        return debugPaused_;
    }

    // 네트워크 pause만 본다.
    bool IsNetPaused() const noexcept {
        return netPaused_;
    }

    // 지금까지 진행한 게임 시간(가변 delta의 합)이다.
    double GameTimeSeconds() const noexcept {
        return gameTime_;
    }

    // 지금까지 진행한 unscaled 시간이다.
    double UnscaledTimeSeconds() const noexcept {
        return unscaledTime_;
    }

    // 실행한 고정 스텝 수다.
    uint64 FixedStepCount() const noexcept {
        return fixedSteps_;
    }

    // 고정 스텝으로 진행한 시간이다. 스텝 길이가 바뀐 시점의 값을 기준점으로 두고 그 뒤 스텝 수 ×
    // 현재 스텝 길이를 더하므로, 길이를 바꿔도 이미 지난 시간이 다시 계산되지 않는다.
    double FixedTimeSeconds() const noexcept {
        return fixedTimeBase_ +
               static_cast<double>(fixedSteps_ - fixedStepsBase_) * policy_.fixedStepSeconds;
    }

    // 마지막으로 계획한 프레임 번호다. Advance 전에는 0이다.
    uint64 FrameIndex() const noexcept {
        return frameIndex_;
    }

private:
    // 두 pause가 모두 꺼졌으면 대기 중인 단일 스텝 요청을 버린다.
    void DropSingleStepWhenRunning() noexcept {
        if (!IsPaused()) {
            singleStepPending_ = false;
        }
    }

    TimeStepPolicy policy_;
    double timeScale_ = 1.0;
    bool gamePaused_ = false;
    bool debugPaused_ = false;
    bool netPaused_ = false;
    bool fixedAccumulationHeld_ = false;
    double fixedAccumulationScale_ = 1.0;
    double accumulator_ = 0.0;
    double gameTime_ = 0.0;
    double unscaledTime_ = 0.0;
    uint64 fixedSteps_ = 0;
    uint64 frameIndex_ = 0;
    double fixedTimeBase_ = 0.0;
    uint64 fixedStepsBase_ = 0;
    double singleStepDelta_ = 0.0;
    bool singleStepPending_ = false;
    double minGameFrameSeconds_ = 0.0;
    double maxGameFrameSeconds_ = platform::PlatformMath::Infinity<double>();
};

} // namespace rocks
