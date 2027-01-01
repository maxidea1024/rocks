#pragma once

#include <NetBase/NetWatchedClock.h>

namespace rocks::net {

// 소켓을 어디까지 읽었고 언제 멈춰 있었는지다(Docs/Design/GameNetworking 7.54절). 시한과 손실은 다
// 읽은 때로 정한다: 이쪽이 멈춰 있던 동안 온 답은 아직 소켓에 있다.
//
// 사용 예:
//   const bool hasStalled = watch.BeginReceive(nowNs); // 읽기 앞
//   ...                                                // 소켓이나 줄을 비운다
//   watch.EndReceive(throughNs, true, socket.NowNs()); // 읽기 뒤, 처리하기 앞
//   const bool hasStalledAgain = watch.BeginSend(nowNs);
class NetReadWatch {
public:
    void Start(uint64 nowNs) noexcept {
        *this = NetReadWatch();
        clock_.Update(nowNs);
        readThroughNs_ = nowNs;
        receiveNs_ = nowNs;
        quietSinceNs_ = nowNs;
    }

    // Receive가 읽기 시작한다. 앞의 읽기가 끝난 뒤로 멈춰 있었으면 참이다.
    bool BeginReceive(uint64 nowNs) noexcept {
        const uint64 passed = Since(receiveNs_, nowNs);
        passedNs_ = passed < NetWatchedClock::MaxStepNs ? passed : NetWatchedClock::MaxStepNs;
        receiveNs_ = nowNs;
        const uint64 gap = Since(quietSinceNs_, nowNs);
        const bool hasStalled = gap > LimitNs();
        LearnGap(gap);
        return hasStalled;
    }

    // Receive가 읽기를 끝냈다. throughNs까지 온 것은 모두 꺼냈다. 다 꺼내지 못했으면 0이다.
    // isReading이 거짓이면 읽는 쪽을 일부러 세워 둔 것이라, 나아가지 못한 시간을 세지 않는다.
    void EndReceive(uint64 throughNs, bool isReading, uint64 nowNs) noexcept {
        quietSinceNs_ = nowNs;
        if (throughNs > readThroughNs_) {
            readThroughNs_ = throughNs;
            clock_.Update(throughNs);
            behindNs_ = 0;
            return;
        }

        behindNs_ += isReading ? passedNs_ : 0;
        if (behindNs_ >= MaxBehindNs && receiveNs_ > readThroughNs_) {
            // 비울 수 없게 쏟아진다. 시한과 손실이 영영 서지 않게 지금까지 읽은 것으로 친다.
            readThroughNs_ = receiveNs_;
            clock_.Update(receiveNs_, behindNs_);
            behindNs_ = 0;
        }
    }

    // Send를 시작한다. 읽기가 끝난 뒤로 멈춰 있었으면 참이다. 그 멈춤은 다음 BeginReceive가 다시
    // 세지 않는다.
    bool BeginSend(uint64 nowNs) noexcept {
        const uint64 gap = Since(quietSinceNs_, nowNs);
        if (gap <= LimitNs()) {
            return false;
        }

        LearnGap(gap);
        quietSinceNs_ = nowNs;
        return true;
    }

    // 이때까지 온 것은 모두 처리했거나 처리하는 중이다. 뒤로 가지 않는다.
    uint64 ReadThroughNs() const noexcept {
        return readThroughNs_;
    }

    const NetWatchedClock& Clock() const noexcept {
        return clock_;
    }

private:
    // 다 읽지 못한 채 이만큼 받았으면 지금까지 읽은 것으로 친다.
    static constexpr uint64 MaxBehindNs = 1'000'000'000;
    // 늘 걸리던 간격의 이 배를 넘으면 멈춘 것이다. 아래의 둘로 자른다.
    static constexpr uint64 StallFactor = 4;
    static constexpr uint64 MinStallNs = 100'000'000;
    static constexpr uint64 MaxStallNs = 1'000'000'000;
    static constexpr uint64 GapWeight = 8;

    static uint64 Since(uint64 startNs, uint64 nowNs) noexcept {
        return nowNs > startNs ? nowNs - startNs : 0;
    }

    uint64 LimitNs() const noexcept {
        const uint64 limit = usualGapNs_ * StallFactor;
        return limit < MinStallNs ? MinStallNs : (limit < MaxStallNs ? limit : MaxStallNs);
    }

    // 한도까지만 배운다. 한 번의 긴 멈춤이 다음 멈춤을 가리지 않는다.
    void LearnGap(uint64 gapNs) noexcept {
        const uint64 limit = LimitNs();
        const uint64 seen = gapNs < limit ? gapNs : limit;
        usualGapNs_ = (usualGapNs_ * (GapWeight - 1) + seen) / GapWeight;
    }

    NetWatchedClock clock_;
    uint64 readThroughNs_ = 0;
    uint64 receiveNs_ = 0;    // 마지막 Receive의 시작
    uint64 passedNs_ = 0;     // 그 앞의 Receive부터 지난 시간. 한 걸음까지만 센다
    uint64 behindNs_ = 0;     // 나아가지 못한 채 받은 시간
    uint64 quietSinceNs_ = 0; // 마지막으로 읽기를 끝낸 때나 멈춤을 알아챈 Send의 시작
    uint64 usualGapNs_ = 0;
};

} // namespace rocks::net
