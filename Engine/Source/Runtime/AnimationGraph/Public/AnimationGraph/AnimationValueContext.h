#pragma once

#include <AnimationGraph/AnimationRemainingTime.h>
#include <AnimationGraph/AnimationSyncPoint.h>
#include <AnimationGraph/AnimationValueFrame.h>
#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Curves/TangentCurve.h>

namespace rocks {

struct AnimationActiveTransition;

// 값 노드의 계산 함수가 받는 문맥이다(Docs/Design/AnimationGraph 13.3절). 한 인스턴스를 계산하는
// 스레드 하나만 쓴다.
//
// 사용 예(상태가 있는 노드 — valueStateSize와 valueStateAlign을 적었다):
//   auto& state = context.State<FollowState>();
//   if (context.IsRestarted()) { state.value = inputs[0].AsFloat(); }
//   state.value = Approach(state.value, inputs[0].AsFloat(), context.DeltaSeconds());
//   outputs[0] = AnimationValueSlot::FromFloat(state.value);
class ROCKS_ANIMATIONGRAPH_API AnimationValueContext {
public:
    explicit AnimationValueContext(const AnimationValueFrame& frame = {}) noexcept : frame_(frame) {
    }

    // 노드의 상태다. 캐릭터마다 따로 있고 처음에는 0으로 채워져 있다. T의 크기를 노드의 서술에
    // 적어야 한다.
    template <typename T>
    T& State() noexcept {
        ROCKS_ASSERT(frame_.state != nullptr);
        return *static_cast<T*>(frame_.state);
    }

    // 흐른 시간(초)이다.
    double DeltaSeconds() const noexcept {
        return frame_.deltaSeconds;
    }

    // 앞 갱신에 이 노드를 계산하지 않았는지다. 처음도 참이다. 상태는 저절로 지워지지 않으므로
    // 참이면 노드가 다시 시작한다.
    bool IsRestarted() const noexcept {
        return frame_.restarted;
    }

    // 마지막으로 평가한 결과의 애니메이션 커브다. 없는 이름이면 0이다.
    float PoseCurve(Name name) const noexcept;

    // 상태 기계의 값이다(16.7절). machine을 비우면 이 조건을 가진 상태 기계이고, state를 비우면
    // 지금 상태다. 없는 이름이면 아직 들어가지 않은 상태와 같은 값이다: 시간과 가중은 0, 남은
    // 시간은 가장 큰 유한한 값, 남은 비율은 1이다.
    float StateSeconds(Name machine) const noexcept;
    float StateWeight(Name machine, Name state) const noexcept;
    float StateRemainingSeconds(Name machine, Name state) const noexcept;
    float StateRemainingFraction(Name machine, Name state) const noexcept;

    // 지금 계산하는 조건의 전이가 쓸 수 있는 요청이 와 있는지다(17.2절). 그 전이가 일어나면
    // 요청을 쓴 것이 된다. 상태 기계의 조건이 아니면 거짓이다.
    bool IsTransitionRequested(Name name) const noexcept;

    // 이 전이 그래프를 가진 전이의 시간이다(17.4절). 순서대로 흐른 시간(초), 섞는 시간(초), 둘의
    // 비율(0–1), 그 비율에 전이의 곡선을 적용한 것이다. 같은 전이가 두 번 진행 중이면 가장
    // 새것이다. 섞는 시간이 0이면 비율은 1이다. 전이 그래프가 아니면 시간은 0이고 비율은 1이다.
    float TransitionSeconds() const noexcept;
    float TransitionDuration() const noexcept;
    float TransitionFraction() const noexcept;
    float TransitionAlpha() const noexcept;

    // 앞 갱신이 끝났을 때 동기 그룹이 있는 지점이다(18.8절). 그 갱신에 그룹에 든 재생이 없었으면
    // 비어 있다. 계산 함수가 끝날 때까지만 쓴다.
    Optional<AnimationSyncPoint> SyncGroup(Name group) const noexcept;

    // 그래프의 커브 표다. index는 AnimationSettingsReader::ReadReference가 준 번호다.
    const TangentCurve& Curve(uint32 index) const noexcept {
        return frame_.curves[index];
    }

    // 0으로 나누기처럼 결과를 정해 둔 값으로 바꾼 계산을 알린다. 로그는 남기지 않는다. 인스턴스를
    // 가진 쪽이 한 번만 경고한다.
    void ReportInvalid() noexcept {
        hasInvalid_ = true;
    }

    bool HasInvalid() const noexcept {
        return hasInvalid_;
    }

private:
    AnimationRemainingTime StateRemaining(Name machine, Name state) const noexcept;
    // 진행 중이 아니면 nullptr이다.
    const AnimationActiveTransition* ActiveTransition() const noexcept;

    AnimationValueFrame frame_;
    bool hasInvalid_ = false;
};

} // namespace rocks
