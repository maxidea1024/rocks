#pragma once

#include <AnimationGraph/AnimationBlendPlayStep.h>
#include <AnimationGraph/AnimationBlendSampleStep.h>
#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationSyncRecord.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/Blend/AnimationBlendScratch.h>
#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class AnimationGraphBinding;
struct AnimationBlendData;

// 노드가 갖는 블렌드 재생 하나다(Docs/Design/AnimationGraph 14.6절). 쓰는 방법은
// AnimationClipPlayback과 같다. 블렌드마다 필요한 자리가 달라 만들 때 블렌드를 정하고 바꾸지
// 않는다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다.
class ROCKS_ANIMATIONGRAPH_API AnimationBlendPlayback {
public:
    explicit AnimationBlendPlayback(Allocator& allocator) noexcept
        : player_(allocator), scratch_(allocator) {
    }

    // blend(AnimationGraphData::blends의 번호)를 재생할 자리를 모두 잡는다. 노드의 Create에서
    // 부른다. 오류: 할당 실패.
    Result<void> Create(const AnimationGraphBinding& binding, uint32 blend) noexcept;

    // 다음 갱신이 처음부터 재생하게 한다. 입력과 가중의 완화도 처음으로 돌아간다. 노드의 Reset에서
    // 부른다.
    void Reset() noexcept;

    // 초기화한 뒤로 한 번이라도 진행했는지다.
    bool HasStarted() const noexcept {
        return started_;
    }

    uint32 Blend() const noexcept {
        return blend_;
    }

    const AnimationBlendPlayer& Player() const noexcept {
        return player_;
    }

private:
    friend class AnimationEvaluateContext;
    friend class AnimationGraphInstance;
    friend class AnimationSyncPlayer;
    friend class AnimationUpdateContext;

    void Request(const AnimationBlendPlayStep& step) noexcept;
    void Request(const AnimationBlendSampleStep& step, bool restarted) noexcept;
    // 적어 둔 일을 시작한다. 재생이면 이어서 player_의 EndAdvance나 EndAdvanceWith를 한 번 부른다.
    // 표본은 여기서 다 끝난다.
    void BeginAdvance(const AnimationBlendData& data, double deltaSeconds) noexcept;
    // 마지막 진행이 끝난 자리에서 남은 시간이다.
    AnimationRemainingTime RemainingTime() const noexcept;

    AnimationBlendPlayer player_;
    AnimationBlendScratch scratch_;
    uint32 blend_ = 0;
    bool started_ = false;
    // 스스로 갈 때 재생 위치가 1초에 가는 거리다.
    double ownSpeed_ = 0.0;
    AnimationSyncRecord sync_;

    // 이번 갱신에 적은 일이다(AnimationClipPlayback과 같다).
    Vec2 input_;
    float position_ = 0.0f;
    float rate_ = 1.0f;
    bool sample_ = false;
    bool loop_ = true;
    bool passes_ = false;
    uint64 requested_ = 0;
};

} // namespace rocks
