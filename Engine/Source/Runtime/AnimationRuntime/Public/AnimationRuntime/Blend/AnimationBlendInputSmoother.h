#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

// 평균하는 완화 방식이 축마다 기억하는 입력 수의 상한이다(Docs/Design/AnimationBlend 5.1절).
inline constexpr usize AnimationBlendMaxInputRecords = 256;

// 애니메이션 블렌드 재생 하나의 입력 완화다(UE FBlendFilter — Docs/Design/AnimationBlend 5.1절).
// 축마다 AnimationBlendAxis의 방식과 시간으로 입력을 서서히 따라간다.
//
// 사용 예:
//   AnimationBlendInputSmoother smoother(allocator);
//   if (auto ready = smoother.Initialize(data.axes.View()); !ready) { return ready; }
//   const Vec2d smoothed = smoother.Advance(data.axes.View(), Vec2d(speed, angle), deltaSeconds);
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 번에 한 스레드만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API AnimationBlendInputSmoother {
public:
    explicit AnimationBlendInputSmoother(Allocator& allocator) noexcept;

    // axes로 새로 시작한다. 평균하는 방식을 쓰는 축의 기록을 여기에서 잡으므로 Advance는 할당하지
    // 않는다. 오류: 할당 실패. 실패하면 이 객체는 그대로다.
    Result<void> Initialize(Span<const AnimationBlendAxis> axes) noexcept;

    // 처음 상태로 되돌린다. 다음 진행의 입력에서 다시 시작한다. 기록의 자리는 남긴다.
    void Reset() noexcept;

    // 시간을 deltaSeconds만큼 진행하고 완화한 입력을 돌려준다. 첫 진행은 완화하지 않는다. 시간이
    // 0.0001초 이하면 상태를 바꾸지 않고 지난 결과를 돌려주고, 아직 진행한 적이 없으면 input이다.
    //
    // 결과는 축 범위 밖일 수 있다. smoothingTime이 0보다 큰 Spring이면서 감싸지 않는 축만, 진행한
    // 뒤에 범위로 자른다. 감싸는 축은 진행할 때 input에 가까운 쪽으로 돌므로 결과가 min보다 작거나
    // max보다 클 수 있다.
    //
    // 계약(ROCKS_ASSERT): axes는 Initialize에 준 것과 같다. input은 유한하고, deltaSeconds는
    // 유한하고 0 이상이다.
    Vec2d Advance(Span<const AnimationBlendAxis> axes, Vec2d input, double deltaSeconds) noexcept;

private:
    // 평균하는 방식의 지난 입력이다. 프레임이 짧으면 이어진 입력 여럿을 합친 것이다.
    struct Record {
        // 처음 넣은 입력의 시각이다.
        double firstTime = 0.0;
        // 넣은 시각과 입력의 합이다. 나이는 평균 시각으로 잰다.
        double timeSum = 0.0;
        double valueSum = 0.0;
        uint32 count = 0;
    };

    struct AxisState {
        explicit AxisState(Allocator& allocator) noexcept : records(allocator) {
        }

        // 자리를 돌려 쓴다. 평균하는 방식의 축에만 있다.
        Array<Record> records;
        // 쓴 자리의 수와 마지막에 쓴 자리다.
        usize recordCount = 0;
        usize lastRecord = 0;
        double time = 0.0;
        // 지난 결과와, Spring의 속도다.
        double value = 0.0;
        double rate = 0.0;
    };

    static double AdvanceAxis(const AnimationBlendAxis& axis, AxisState& state, double input,
                              double deltaSeconds) noexcept;
    static void MoveNearInput(const AnimationBlendAxis& axis, AxisState& state,
                              double input) noexcept;
    static double AverageRecords(const AnimationBlendAxis& axis, AxisState& state,
                                 double input) noexcept;

    AxisState axes_[2];
    uint32 axisCount_ = 0;
    bool started_ = false;
};

} // namespace rocks
