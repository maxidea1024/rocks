#pragma once

#include <AnimationRuntime/Blend/AnimationBlendInputSmoother.h>
#include <AnimationRuntime/Blend/AnimationBlendSamplePlayback.h>
#include <AnimationRuntime/Blend/AnimationBlendStep.h>
#include <AnimationRuntime/Blend/AnimationBlendWeightSmoother.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

struct AnimationBlendData;

// 한 번의 진행에서 세는 바퀴 수의 상한이다. 더 돌았으면 재생 위치는 맞지만 이벤트와 root motion은
// 이만큼만 낸다.
inline constexpr int32 AnimationBlendMaxLoops = 1000;

// 애니메이션 블렌드 하나의 재생이다(UE UBlendSpace::TickAssetPlayer — Docs/Design/AnimationBlend
// 6장). 입력을 완화하고, 표본 가중을 구하고, 표본의 시간을 함께 진행한다. 표본의 길이가 달라도 재생
// 위치(0에서 1)는 같다.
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
        : inputSmoother_(allocator), weightSmoother_(allocator), samples_(allocator) {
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

    // 재생 위치를 바로 옮긴다. 완화의 상태는 그대로다. Samples()의 구간은 옛 위치에서 새 위치까지가
    // 되므로, 그 사이의 이벤트를 내려면 이어서 ExtractAnimationBlendEvents를 부른다.
    // 계약(ROCKS_ASSERT): data는 위와 같다. position은 유한하다. 0에서 1로 자른다.
    void SetPosition(const AnimationBlendData& data, double position) noexcept;

    // 재생 위치다(0에서 1).
    double Position() const noexcept {
        return position_;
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

private:
    // 재생 위치를 한 번 옮긴 결과다.
    struct PositionMove {
        double from = 0.0;
        double to = 0.0;
        int32 loops = 0;
    };

    PositionMove AdvancePosition(double distance, bool loop) const noexcept;
    void WriteSamples(const AnimationBlendData& data, const PositionMove& move) noexcept;

    AnimationBlendInputSmoother inputSmoother_;
    AnimationBlendWeightSmoother weightSmoother_;
    // 표본 수만큼 자리를 잡는다.
    Array<AnimationBlendSamplePlayback> samples_;
    double position_ = 0.0;
    Vec2d smoothedInput_;
    // 삼각형 검색의 시작점이다(FindAnimationBlendWeights).
    uint32 triangle_ = 0;
};

} // namespace rocks
