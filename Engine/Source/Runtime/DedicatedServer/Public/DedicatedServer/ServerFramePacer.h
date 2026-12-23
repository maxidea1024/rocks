#pragma once

#include <Base/Types.h>

// 전용 서버 frame의 박자 계산이다(Docs/Design/BuildTargets 3.7절 BS7c, Docs/Design/GameNetworking
// 2.5절). 시계를 읽거나 자지 않는 값 타입이라 시험이 시각을 마음대로 준다. 실제 대기는
// ServerLoop가 한다.
namespace rocks {

// frame 하나를 시작하기 전에 할 일이다.
struct ServerFramePlan {
    // 이 frame을 시작하기 전에 기다릴 시간이다. 이미 늦었으면 0이다.
    uint64 waitNanoseconds = 0;
    // 따라잡기 상한을 넘어 버린 frame 수다. 0이 아니면 게임 시간이 실제보다 그만큼 느려졌다.
    uint64 droppedFrames = 0;
};

// n번째 frame의 마감을 `첫 frame 시각 + n초 / framesPerSecond`로 정한다. 간격을 더해 가지 않고
// 매번 첫 frame에서 계산하므로 오래 돌아도 박자가 밀리지 않는다.
//
// 사용 예:
//   ServerFramePacer pacer(60, 4);
//   for (;;) {
//       const ServerFramePlan plan = pacer.PlanFrame(platform::MonotonicNanoseconds());
//       sleeper.SleepNanoseconds(plan.waitNanoseconds);
//       RunOneFrame();
//   }
class ROCKS_DEDICATEDSERVER_API ServerFramePacer {
public:
    // framesPerSecond는 [1, MaxFramesPerSecond], maxCatchUpFrames는 1 이상이어야 한다(범위 밖은 그
    // 끝으로 자른다). maxCatchUpFrames는 밀렸을 때 쉬지 않고 이어 돌릴 수 있는 frame 수다(지금
    // frame 포함).
    static constexpr uint32 MaxFramesPerSecond = 1000;

    ServerFramePacer(uint32 framesPerSecond, uint32 maxCatchUpFrames) noexcept;

    // frame마다 시작 직전에 한 번 부른다. now는 단조 시계의 나노초이고 앞 호출보다 작지 않아야
    // 한다. 첫 호출이 박자의 시작이고 기다리지 않는다.
    ServerFramePlan PlanFrame(uint64 now) noexcept;

    uint32 FramesPerSecond() const noexcept {
        return framesPerSecond_;
    }

private:
    // 첫 frame에서 frame까지의 시간이다.
    uint64 OffsetOf(uint64 frame) const noexcept;
    // elapsed까지 마감이 된 마지막 frame 번호다.
    uint64 LastDueFrame(uint64 elapsed) const noexcept;

    uint64 origin_ = 0;
    // 다음에 시작할 frame 번호다(첫 frame이 0).
    uint64 nextFrame_ = 0;
    uint32 framesPerSecond_;
    uint32 maxCatchUpFrames_;
    bool started_ = false;
};

} // namespace rocks
