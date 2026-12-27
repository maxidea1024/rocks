#pragma once

#include <AnimationGraph/AnimationClipPlayStep.h>
#include <AnimationGraph/AnimationClipSampleStep.h>
#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationSyncRecord.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Base/Compiler.h>
#include <Base/Types.h>

namespace rocks {

struct AnimationClipData;
struct AnimationGraphData;

// 노드가 갖는 클립 재생 하나다(Docs/Design/AnimationGraph 14.6절). 갱신에서는 하려는 일을 적기만
// 하고, 그래프를 다 갱신한 뒤 인스턴스가 시간을 옮긴다.
//
// 사용 예(노드의 상태):
//   Result<void> Update(AnimationUpdateContext& context, const Settings& settings) noexcept {
//       AnimationClipPlayStep step;
//       step.clip = settings.clip;
//       step.rate = context.Value(0).AsFloat();
//       return context.Play(playback_, step);
//   }
//
//   Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&) noexcept {
//       return context.Evaluate(playback_);
//   }
class ROCKS_ANIMATIONGRAPH_API AnimationClipPlayback {
public:
    // 다음 갱신이 처음부터 재생하게 한다. 노드의 Reset에서 부른다.
    void Reset() noexcept {
        started_ = false;
        sync_ = AnimationSyncRecord();
#if ROCKS_WITH_EDITOR_DATA
        movesAt_ = 0;
#endif
    }

    // 초기화한 뒤로 한 번이라도 진행했는지다. 거짓이면 아래 값에는 뜻이 없다.
    bool HasStarted() const noexcept {
        return started_;
    }

    // 지금까지 진행한 횟수다. 갱신이 실패해 진행하지 못했으면 늘지 않는다. Travel이 이미 본
    // 구간인지 알 때 쓴다.
    uint64 AdvanceCount() const noexcept {
        return advances_;
    }

    // 재생하는 클립이다(AnimationGraphData::clips의 번호).
    uint32 Clip() const noexcept {
        return clip_;
    }

    // 클립의 시간(초)이다.
    double Seconds() const noexcept {
        return travel_.endSeconds;
    }

    // 마지막 갱신에서 지나간 구간이다.
    const ClipTravel& Travel() const noexcept {
        return travel_;
    }

private:
    friend class AnimationGraphInstance;
    friend class AnimationSyncPlayer;
    friend class AnimationUpdateContext;

    void Request(const AnimationClipPlayStep& step) noexcept;
    void Request(const AnimationClipSampleStep& step, bool restarted) noexcept;
    // 적어 둔 일을 시작해 출발할 시간(start_)을 정한다. 이어서 EndAdvance를 한 번 부른다.
    void BeginAdvance(const AnimationGraphData& data) noexcept;
    // 이번 진행이 편집기가 옮긴 자리에서 출발하는지다(MoveTo).
    bool IsMoved() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
        return movesAt_ != 0 && movesAt_ == requested_;
#else
        return false;
#endif
    }

#if ROCKS_WITH_EDITOR_DATA
    // 번호가 update인 갱신이 seconds에서 출발하게 한다(21.7.4절).
    void MoveTo(double seconds, uint64 update) noexcept {
        movedSeconds_ = seconds;
        movesAt_ = update;
    }
#endif

    // seconds에서 스스로 갈 구간이다. 표본이면 늘 정해진 구간이다. clip은 재생하는 클립의 자료다.
    ClipTravel OwnTravel(const AnimationClipData& clip, double seconds,
                         double deltaSeconds) const noexcept;
    // travel을 갔다. follows가 참이면 다른 재생을 따라간 것이다.
    void EndAdvance(const AnimationClipData& clip, const ClipTravel& travel, double deltaSeconds,
                    bool follows) noexcept;
    // 스스로 갈 때 1초에 가는 클립 시간이다.
    double OwnSpeed(const AnimationClipData& clip) const noexcept;
    // 마지막 진행이 끝난 자리에서 남은 시간이다.
    AnimationRemainingTime RemainingTime(const AnimationClipData& clip) const noexcept;

    ClipTravel travel_;
    uint64 advances_ = 0;
    uint32 clip_ = 0;
    bool started_ = false;
    // 이번 진행이 출발하는 시간(초)이다.
    double start_ = 0.0;
    // 마지막 진행에서 1초에 간 클립 시간이다. 처음 재생한 뒤로 정한 적이 없으면 hasSpeed_가
    // 거짓이다.
    double speed_ = 0.0;
    bool hasSpeed_ = false;
    AnimationSyncRecord sync_;

    // 이번 갱신에 적은 일이다.
    uint32 nextClip_ = 0;
    // 재생이면 시작 시간, 표본이면 갈 시간이다.
    float seconds_ = 0.0f;
    float rate_ = 1.0f;
    bool sample_ = false;
    bool loop_ = true;
    // 노드의 가중 가운데 이 재생의 몫이다.
    float weight_ = 1.0f;
    float rootMotion_ = 1.0f;
    // 표본이 지난 시간에서 지나간 것으로 볼지다.
    bool passes_ = false;
    // 일을 적은 갱신의 번호다. 한 갱신에 두 번 적는 것을 막는다.
    uint64 requested_ = 0;

#if ROCKS_WITH_EDITOR_DATA
    double movedSeconds_ = 0.0;
    uint64 movesAt_ = 0;
#endif
};

} // namespace rocks
