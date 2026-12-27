#pragma once

#include <AnimationRuntime/Blend/AnimationBlendInputSmoother.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkerSync.h>
#include <AnimationRuntime/Blend/AnimationBlendPositionMove.h>
#include <AnimationRuntime/Blend/AnimationBlendSamplePlayback.h>
#include <AnimationRuntime/Blend/AnimationBlendStep.h>
#include <AnimationRuntime/Blend/AnimationBlendWeightSmoother.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

struct AnimationBlendData;

// 애니메이션 블렌드 하나의 재생이다(UE UBlendSpace::TickAssetPlayer — Docs/Design/AnimationBlend
// 6장). 입력을 완화하고, 표본 가중을 구하고, 표본의 시간을 함께 진행한다. 표본의 길이가 달라도 재생
// 위치(0에서 1)는 같다. 동기 마커를 쓰면 이끄는 표본의 위치가 재생 위치이고, 마커가 있는 나머지는
// 같은 마커 지점으로 간다.
//
// 사용 예:
//   AnimationBlendPlayer player(allocator);
//   if (auto ready = player.Initialize(data); !ready) { return ready; }
//   AnimationBlendStep step;                                  // 프레임마다
//   step.input = Vec2d(speed, angle);
//   step.deltaSeconds = deltaSeconds;
//   player.Advance(data, step);
//   const Optional<Transform3f> moved =
//       ExtractAnimationBlendRootMotion(data, bindings.View(), player.Samples());
//   EvaluateAnimationBlend(bones, required, data, bindings.View(), player, false, pose, scratch);
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 스레드만 바꾼다. 바꾸지 않는
// 동안에는 여러 스레드가 읽어도 된다.
class ROCKS_ANIMATIONRUNTIME_API AnimationBlendPlayer {
public:
    explicit AnimationBlendPlayer(Allocator& allocator) noexcept
        : inputSmoother_(allocator), weightSmoother_(allocator), markerSync_(allocator),
          samples_(allocator) {
    }

    // data를 처음부터 재생한다. 필요한 자리를 모두 여기에서 잡으므로 다른 함수는 할당하지 않는다.
    // 오류: 할당 실패. 실패하면 이 객체는 그대로다.
    Result<void> Initialize(const AnimationBlendData& data) noexcept;

    // 처음 상태로 되돌린다. 재생 위치는 0이고, 다음 진행이 그 입력에서 완화 없이 시작한다.
    void Reset() noexcept;

    // 시간을 진행한다. deltaSeconds가 0이어도 표본을 구하므로, 처음 자세를 평가하기 전에 한 번
    // 부른다. 계약(ROCKS_ASSERT): data는 Initialize에 준 것과 같다. step의 값은 유한하고
    // deltaSeconds는 0 이상이다.
    void Advance(const AnimationBlendData& data, const AnimationBlendStep& step) noexcept;

    // Advance를 둘로 나눈 앞부분이다. 입력과 가중을 완화한다. 동기 그룹처럼 블렌드가 갈 구간을
    // 밖에서 정할 때 쓴다(Docs/Design/AnimationBlend 6.1절). 이어서 EndAdvance나 EndAdvanceWith를
    // 꼭 한 번 부른다. 그 사이에는 아래 다섯 함수로 묻고, 다른 진행 함수는 부르지 않는다.
    //
    // 사용 예:
    //   player.BeginAdvance(data, step);
    //   if (player.LeadingSample(data) == NoAnimationBlendSample) {
    //       player.EndAdvance(data);
    //   } else {
    //       player.EndAdvanceWith(data, group.TravelFrom(player.LeadingSeconds(data)));
    //   }
    //
    // 계약(ROCKS_ASSERT): Advance와 같다. 앞의 진행이 끝났다.
    void BeginAdvance(const AnimationBlendData& data, const AnimationBlendStep& step) noexcept;

    // 마커를 대표하는 표본이다. 마커가 있는 움직이는 표본 가운데 가중이 가장 큰 것이고, 없으면
    // NoAnimationBlendSample이다. 계약(ROCKS_ASSERT): BeginAdvance 뒤다. 아래 넷도 같다.
    uint32 LeadingSample(const AnimationBlendData& data) const noexcept;

    // 대표 표본이 출발할 클립 시간이다. 계약(ROCKS_ASSERT): 대표 표본이 있다. LeadingRate도 같다.
    double LeadingSeconds(const AnimationBlendData& data) const noexcept;

    // 대표 표본이 스스로 갈 때 1초에 가는 클립 시간이다. 거꾸로 가면 음수다.
    double LeadingRate(const AnimationBlendData& data) const noexcept;

    // 움직이는 표본이 있는지다. 거짓이면 블렌드의 길이가 0이다.
    bool CanMove(const AnimationBlendData& data) const noexcept;

    // 스스로 갈 때 재생 위치가 1초에 가는 거리다. 움직이는 표본이 없으면 0이다.
    double OwnPositionSpeed(const AnimationBlendData& data) const noexcept;

    // Advance를 둘로 나눈 뒷부분이다. 자기 속도로 간다.
    // 계약(ROCKS_ASSERT): data는 BeginAdvance에 준 것과 같다. 아래 둘도 같다.
    void EndAdvance(const AnimationBlendData& data) noexcept;

    // 대표 표본이 travel을 가고, 나머지는 블렌드의 규칙으로 따라온다. 구간의 시작이
    // LeadingSeconds와 다르면 먼저 거기로 옮긴다. 옮긴 만큼은 표본의 구간에 들어가지 않는다.
    // 계약(ROCKS_ASSERT): 대표 표본이 있고, travel의 두 시간은 그 클립의 길이 안이다.
    void EndAdvanceWith(const AnimationBlendData& data, const ClipTravel& travel) noexcept;

    // 재생 위치가 move를 간다. 시작이 Position과 다르면 먼저 거기로 옮긴다.
    // 계약(ROCKS_ASSERT): 두 위치는 0에서 1 사이다.
    void EndAdvanceWith(const AnimationBlendData& data,
                        const AnimationBlendPositionMove& move) noexcept;

    // 입력과 가중은 Advance처럼 완화하고, 재생 위치는 position으로 간다. 위치를 값으로 주는 표본이
    // 쓴다(Docs/Design/AnimationGraph 14.6절). step.playRate는 쓰지 않는다. passes가 참이면 지난
    // 위치에서 position까지 지나간 것으로 본다. 반복이면 가까운 쪽으로 간다(TravelClipTo). 거짓이면
    // 바로 옮기고, 표본은 움직이지 않은 것이 된다. 마커를 쓰면 이끄는 표본이 position에 가고
    // 나머지는 같은 마커 지점으로 간다. passes가 거짓이면 처음부터 다시 맞춘다.
    // 계약(ROCKS_ASSERT): Advance와 같다. position은 유한하다. 0에서 1로 자른다.
    void AdvanceTo(const AnimationBlendData& data, const AnimationBlendStep& step, double position,
                   bool passes) noexcept;

    // 재생 위치를 바로 옮긴다. 완화의 상태는 그대로다. Samples()의 구간은 옛 위치에서 새 위치까지가
    // 되므로, 그 사이의 이벤트를 내려면 이어서 ExtractAnimationBlendEvents를 부른다. 순간
    // 이동이므로 이 구간으로 root motion을 뽑지 않는다. 마커를 쓰면 이끄는 표본이 그 위치에 가고
    // 나머지는 같은 마커 지점에 다시 맞춘다. 계약(ROCKS_ASSERT): data는 위와 같다. position은
    // 유한하다. 0에서 1로 자른다.
    void SetPosition(const AnimationBlendData& data, double position) noexcept;

    // 블렌드의 길이(초)다. 지금 가중에서 재생 배율 1로 한 바퀴를 도는 시간이다. 축의
    // 배율(rateAxis)은 넣지 않는다. 마커로 맞추고 matchMarkerPhases가 꺼져 있으면 이끄는 표본의
    // 길이다. 움직이는 표본이 없거나 진행한 적이 없으면 0이다. 계약(ROCKS_ASSERT): data는
    // Initialize에 준 것과 같다.
    double Length(const AnimationBlendData& data) const noexcept;

    // 재생 위치다(0에서 1).
    double Position() const noexcept {
        return position_;
    }

    // 마지막 Advance에서 재생 위치가 1초에 가는 거리다. 뒤로 가면 음수다. 움직이는 표본이 없거나
    // AdvanceTo로 옮겼으면 0이다. 마커를 쓰면 이끄는 표본의 속도다. EndAdvanceWith로 갔으면 간 거리
    // ÷ 진행 시간이고, 시간이 흐르지 않았거나 반복하지 않는 재생이 끝에 멈춰 있으면 앞의 값이다.
    // 앞의 값이 없으면 OwnPositionSpeed다.
    double PositionSpeed() const noexcept {
        return positionSpeed_;
    }

    // 마지막 Advance에서 움직이는 표본이 있었는지다. 거짓이면 블렌드의 길이가 0이다. AdvanceTo로
    // 옮겼으면 거짓이다.
    bool HasMovingSample() const noexcept {
        return hasMovingSample_;
    }

    // 마지막 진행에서 재생 위치가 끝을 넘은 횟수다. 뒤로 넘었으면 음수다.
    int32 PositionLoops() const noexcept {
        return positionLoops_;
    }

    // 완화한 입력이다. 축 범위 밖일 수 있다(AnimationBlendInputSmoother::Advance). 진행한 적이
    // 없으면 0이다.
    Vec2d SmoothedInput() const noexcept {
        return smoothedInput_;
    }

    // 마지막 진행의 표본이다. 가중이 큰 순서이고, 진행한 적이 없으면 비어 있다. 이 객체를 바꿀
    // 때까지 유효하다.
    Span<const AnimationBlendSamplePlayback> Samples() const noexcept {
        return samples_.View();
    }

    // Samples()에 있는 표본의 본별 가중이다. AnimationBlendData::boneSpeeds와 같은 순서이고,
    // 항목마다 모든 표본을 더하면 1이다. 본별 속도가 없으면 비어 있다. 유효 기간은 위와 같다.
    Span<const float> BoneWeights(uint32 sample) const noexcept {
        return weightSmoother_.BoneWeights(sample);
    }

private:
    void AdvanceWeights(const AnimationBlendData& data, const AnimationBlendStep& step) noexcept;
    AnimationBlendPositionMove MovePosition(const AnimationBlendData& data) noexcept;
    void FinishWith(const AnimationBlendData& data,
                    const AnimationBlendPositionMove& move) noexcept;
    void WriteSamples(const AnimationBlendData& data,
                      const AnimationBlendPositionMove& move) noexcept;

    AnimationBlendInputSmoother inputSmoother_;
    AnimationBlendWeightSmoother weightSmoother_;
    AnimationBlendMarkerSync markerSync_;
    // 표본 수만큼 자리를 잡는다.
    Array<AnimationBlendSamplePlayback> samples_;
    double position_ = 0.0;
    double positionSpeed_ = 0.0;
    bool hasMovingSample_ = false;
    int32 positionLoops_ = 0;
    Vec2d smoothedInput_;
    // 삼각형 검색의 시작점이다(FindAnimationBlendWeights).
    uint32 triangle_ = 0;
    // 마지막 진행의 AnimationBlendStep::loop다.
    bool loop_ = true;
    // BeginAdvance와 EndAdvance의 사이다. 아래 둘은 그동안만 뜻이 있다.
    bool isAdvancing_ = false;
    double deltaSeconds_ = 0.0;
    // 재생 배율이다. 축의 배율까지 곱했다.
    double rate_ = 0.0;
};

} // namespace rocks
