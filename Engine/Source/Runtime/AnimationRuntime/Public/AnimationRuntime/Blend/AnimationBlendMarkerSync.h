#pragma once

#include <AnimationRuntime/Blend/AnimationBlendPositionMove.h>
#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

struct AnimationBlendData;

// 애니메이션 블렌드 재생 하나의 동기 마커 맞추기다(UE UBlendSpace::TickAssetPlayer의 marker sync —
// Docs/Design/AnimationBlend 6.2절). 이끄는 표본이 자기 시간으로 가고, 마커가 있는 나머지가 같은
// 마커를 지나 같은 지점으로 간다. AnimationBlendPlayer가 쓴다.
//
// 사용 예(진행 한 번):
//   const uint32 leader = AnimationBlendMarkerSync::FindLeader(data, weights);
//   if (leader == NoAnimationBlendSample) {
//       sync.Reset();                                         // 재생 위치로 맞춘다
//   } else {
//       move = sync.Follow(data, weights, leader, position, deltaSeconds, rate, loop);
//   }
//   const ClipTravel* travel = sync.Travel(sample);           // 마커가 없는 표본이면 null
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 스레드만 바꾼다.
class ROCKS_ANIMATIONRUNTIME_API AnimationBlendMarkerSync {
public:
    explicit AnimationBlendMarkerSync(Allocator& allocator) noexcept : states_(allocator) {
    }

    // data로 새로 시작한다. 다른 함수는 할당하지 않는다. 오류: 할당 실패. 실패하면 그대로다.
    Result<void> Initialize(const AnimationBlendData& data) noexcept;

    // 마커의 상태를 버린다. 다음 Follow가 이끄는 표본을 재생 위치에 놓고 다시 맞춘다.
    void Reset() noexcept;

    // 이끄는 표본이다. 마커가 있는 움직이는 표본 가운데 전체 가중이 가장 큰 것이고, 없으면
    // NoAnimationBlendSample이다. weights는 가중이 큰 순서다.
    static uint32 FindLeader(const AnimationBlendData& data,
                             Span<const AnimationBlendWeight> weights) noexcept;

    // 이끄는 표본을 deltaSeconds × rate × 표본의 배율만큼 보내고 나머지를 맞춘다. 새로 나타난
    // 표본은 position에서 가장 가까운 같은 지점으로 간다. 시간이 0이어도 부른다. position은 지난
    // 진행이 돌려준 to다.
    // 결과: 이끄는 표본의 시간에서 구한 재생 위치의 이동이다. 이끄는 표본이 바뀌면 from이
    // position과 다를 수 있다.
    // 계약(ROCKS_ASSERT): data는 Initialize에 준 것과 같다. leader는 FindLeader의 결과다.
    AnimationBlendPositionMove Follow(const AnimationBlendData& data,
                                      Span<const AnimationBlendWeight> weights, uint32 leader,
                                      double position, double deltaSeconds, double rate,
                                      bool loop) noexcept;

    // Follow와 같되 이끄는 표본이 갈 곳을 재생 위치로 받는다. 이끄는 표본은 자기 시간에서 move.to의
    // 시간까지 가고(TravelClipTo), 나머지는 좌표가 간 만큼 간다. move.from은 지난 진행이 돌려준
    // to다.
    // 결과: to는 늘 move.to다.
    // 계약(ROCKS_ASSERT): Follow와 같다.
    AnimationBlendPositionMove FollowTo(const AnimationBlendData& data,
                                        Span<const AnimationBlendWeight> weights, uint32 leader,
                                        const AnimationBlendPositionMove& move, bool loop) noexcept;

    // Follow와 같되 이끄는 표본이 지나갈 구간을 클립 시간으로 받는다. 동기 그룹이
    // 쓴다(Docs/Design/AnimationGraph 18.7절). 구간의 시작이 StartSeconds와 다르면 이끄는 표본을
    // 거기로 옮기고, 앞 진행에 있던 표본도 자기 시간에서 가까운 같은 지점으로 다시 옮긴다.
    // 계약(ROCKS_ASSERT): Follow와 같다. travel의 두 시간은 이끄는 클립의 길이 안이다.
    AnimationBlendPositionMove FollowWith(const AnimationBlendData& data,
                                          Span<const AnimationBlendWeight> weights, uint32 leader,
                                          double position, const ClipTravel& travel,
                                          bool loop) noexcept;

    // 다음 Follow에서 leader가 출발할 클립 시간이다. 인자는 거기에 줄 것과 같다.
    double StartSeconds(const AnimationBlendData& data, uint32 leader, double position,
                        bool loop) const noexcept;

    // 재생 위치가 move만큼 갔을 때, 0초부터 이끄는 표본이 지난 마커만큼 나머지를 0초부터 보낸
    // 시간을 구한다(AnimationBlendData::matchMarkerPhases). 상태를 남기지 않는다.
    // 계약(ROCKS_ASSERT): 위와 같다.
    void MatchPhases(const AnimationBlendData& data, Span<const AnimationBlendWeight> weights,
                     uint32 leader, const AnimationBlendPositionMove& move, bool loop) noexcept;

    // 마지막 Follow, FollowTo, FollowWith, MatchPhases에서 표본이 지나간 구간이다. 거기에 없던
    // 표본이거나 마커로 맞추지 않는 표본이면 null이다. 이 객체를 바꿀 때까지 유효하다.
    const ClipTravel* Travel(uint32 sample) const noexcept;

private:
    struct State {
        // 마커 좌표다(SyncMarkerCoordinate). 반복이면 지금 바퀴의 값이다. 반복이 아니면 따르는
        // 표본이 클립의 처음이나 끝을 넘은 만큼도 남긴다. 되돌아올 때 그만큼 더 머문다.
        double coordinate = 0.0;
        ClipTravel travel;
        // 마지막으로 맞춘 진행의 번호다.
        uint64 step = 0;
    };

    // 이끄는 표본이 한 번에 갈 곳이다.
    struct LeaderEnd {
        double start = 0.0;
        double end = 0.0;
        // 세지 못할 만큼 많을 수 있어 실수다.
        double laps = 0.0;
    };

    // 이끄는 표본이 출발할 자리다.
    struct LeaderStart {
        double seconds = 0.0;
        double coordinate = 0.0;
    };

    LeaderStart FindStart(const AnimationBlendData& data, uint32 leader, double position,
                          bool loop) const noexcept;
    void BeginStep() noexcept;
    void AlignAll(const AnimationBlendData& data, Span<const AnimationBlendWeight> weights,
                  uint32 leader, const LeaderStart& start, double position, bool keepsPlaces,
                  bool loop) noexcept;
    void MoveAll(const AnimationBlendData& data, Span<const AnimationBlendWeight> weights,
                 uint32 leader, const LeaderEnd& target, bool loop) noexcept;
    bool WasInLastStep(uint32 sample) const noexcept;
    void Align(const AnimationBlendData& data, uint32 sample, double phase, double near,
               bool loop) noexcept;
    void MoveTo(const AnimationBlendData& data, uint32 sample, double coordinate,
                bool loop) noexcept;

    // 표본 번호 순서다.
    Array<State> states_;
    // 1부터다. 상태의 번호가 이것과 같으면 마지막 진행에 있던 표본이다.
    uint64 step_ = 1;
    // 이끄는 표본이 끝난 자리다. 공통 순서의 자리로 잰 마커 좌표다.
    double phase_ = 0.0;
    // phase_와 앞 진행의 상태를 이어 쓸 수 있다.
    bool synced_ = false;
    // 마지막 Follow의 이끄는 표본이다.
    uint32 leader_ = 0;
    bool loop_ = true;
};

} // namespace rocks
