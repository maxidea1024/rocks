#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <DedicatedServer/ServerFramePacer.h>
#include <Engine/Engine.h>
#include <Launch/Application.h>
#include <Platform/Thread.h>

// 전용 서버의 frame 루프다(Docs/Design/BuildTargets 3.7절 BS7c, Docs/Design/GameNetworking 2.5절).
// 전용 서버의 frame은 네트워크 tick 하나다: tick 간격으로 frame을 돌리고 frame마다 고정 스텝을 한
// 번 실행한다.
namespace rocks {

// 루프가 읽는 시계다. 시험은 시각을 스스로 정하는 시계를 준다.
class ServerLoopClock {
public:
    virtual uint64 NowNanoseconds() noexcept = 0;
    // nanoseconds 이상 기다린다.
    virtual void WaitNanoseconds(uint64 nanoseconds) noexcept = 0;

protected:
    ~ServerLoopClock() = default;
};

// ServerLoopDesc::isExitRequested에 준다. Ctrl-C·SIGTERM에 더해 표준 입력이 끝나도 참이다
// (`--exit-on-input-end`, platform::StandardInputEndWatch). 입력이 pipe일 때만 쓴다. 한 스레드에서
// 부른다.
ROCKS_DEDICATEDSERVER_API bool IsExitRequestedOrInputEnded() noexcept;

struct ServerLoopDesc {
    static constexpr uint32 MinTickRate = 10;
    static constexpr uint32 MaxTickRate = 240;

    // 초당 tick 수다. [MinTickRate, MaxTickRate] 범위여야 한다. 도는 동안 바꾸지 않는다.
    uint32 tickRate = 60;
    // 늦었을 때 쉬지 않고 이어 돌리는 tick 수의 상한이다(1 이상). 넘게 밀린 tick은 버린다.
    uint32 maxCatchUpTicks = 4;
    // 참을 돌려주면 그 frame을 끝으로 엔진 종료를 요청한다. 게임 스레드가 frame마다 부른다.
    bool (*isExitRequested)() noexcept = &launch::IsTerminationRequested;
    // 비우면 OS 시계와 고해상도 대기를 쓴다. 주면 루프보다 오래 살아야 한다.
    ServerLoopClock* clock = nullptr;
};

struct ServerLoopStats {
    // 시작한 tick 수다.
    uint64 ticks = 0;
    // maxCatchUpTicks를 넘게 밀려 버린 tick 수다.
    uint64 droppedTicks = 0;
    // 작업 시간이 tick 간격을 넘은 tick 수다.
    uint64 overrunTicks = 0;
    // 마지막으로 끝난 tick과 지금까지 가장 긴 tick의 작업 시간이다(기다린 시간은 뺀다).
    uint64 lastTickNanoseconds = 0;
    uint64 maxTickNanoseconds = 0;
    // 최근 1초 구간에 실제로 돈 초당 tick 수다. 첫 구간이 끝나기 전에는 0이다.
    double measuredTickRate = 0.0;
};

// 엔진 루프에 끼우는 hook이다. frame의 첫 단계에서 종료 요청을 보고 다음 tick의 마감까지 기다린다.
//
// 사용 예:
//   ServerLoop loop;
//   if (auto ready = loop.TryInitialize({.tickRate = 60}); !ready) { return ready; }
//   loop.Configure(engineConfig, gameConfig.timeStep);
//   engine.Initialize(engineConfig);
//   engine.Run();        // Ctrl-C, RequestExit, maxFrames까지
//
// 스레드: 엔진 게임 스레드 전용이다. 엔진보다 오래 살아야 한다.
class ROCKS_DEDICATEDSERVER_API ServerLoop final : public EngineLoopHooks {
public:
    ServerLoop() noexcept = default;
    ServerLoop(const ServerLoop&) = delete;
    ServerLoop& operator=(const ServerLoop&) = delete;
    ~ServerLoop() = default;

    // 오류: 범위 밖 설정 InvalidArgument, 두 번째 호출 AlreadyExists.
    Result<void> TryInitialize(const ServerLoopDesc& desc) noexcept;

    // 이 루프를 engine의 hook으로 넣고, frame 시간과 World의 고정 스텝을 둘 다 tick 간격으로
    // 맞춘다. timeStep은 서버가 여는 World의 정책이다(보통 GameInstanceConfig::timeStep). 그
    // maxSubsteps와 maxFrameDeltaSeconds가 tick 하나를 다 돌기에 모자라면 올린다(시간 배율의 기본
    // 상한까지). 레벨 WorldSettings의 maxUndilatedFrameTime이 tick 간격보다 짧으면 게임 시간이
    // 느려진다.
    void Configure(EngineConfig& engine, TimeStepPolicy& timeStep) noexcept;

    const ServerLoopStats& Stats() const noexcept {
        return stats_;
    }

    uint32 TickRate() const noexcept {
        return desc_.tickRate;
    }

    void PumpEvents(Engine& engine) noexcept override;
    void BeginShutdown(Engine& engine) noexcept override;

private:
    class PlatformClock final : public ServerLoopClock {
    public:
        void Initialize() noexcept;
        uint64 NowNanoseconds() noexcept override;
        void WaitNanoseconds(uint64 nanoseconds) noexcept override;

    private:
        platform::PreciseSleeper sleeper_;
    };

    // 도는 중인 tick이 있으면 끝내고 작업 시간을 통계에 넣는다.
    void FinishTick(uint64 now) noexcept;
    void MeasureTickRate(uint64 now) noexcept;
    void ReportDropped(uint64 now, uint64 dropped) noexcept;

    ServerLoopDesc desc_;
    ServerFramePacer pacer_{60, 4};
    PlatformClock platformClock_;
    ServerLoopClock* clock_ = nullptr;
    ServerLoopStats stats_;
    // 지금 tick의 작업을 시작한 시각이다.
    uint64 tickStart_ = 0;
    bool tickOpen_ = false;
    uint64 rateWindowStart_ = 0;
    uint64 rateWindowTicks_ = 0;
    // 버린 tick 경고를 마지막으로 남긴 시각, 그 뒤에 모인 수와 가장 긴 tick이다.
    uint64 lastDropReport_ = 0;
    uint64 maxTickSinceReport_ = 0;
    uint64 unreportedDrops_ = 0;
    bool dropReported_ = false;
};

} // namespace rocks
