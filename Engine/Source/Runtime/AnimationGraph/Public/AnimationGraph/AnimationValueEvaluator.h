#pragma once

#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationNodeMemory.h>
#include <AnimationGraph/AnimationValueFrame.h>
#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/AnimationValueUpdate.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

// 캐릭터 하나의 값을 계산한다(Docs/Design/AnimationGraph 13.6절). Initialize에서만 할당한다.
//
// 갱신마다 순서는 이렇다: SetParameters, BeginUpdate, 쓰는 자세 노드마다 EvaluateInputs, 그 뒤
// Value. 여러 자세 노드가 함께 쓰는 명령은 갱신마다 한 번만 계산한다.
//
// 사용 예:
//   evaluator.SetParameters(parameters);
//   evaluator.BeginUpdate(update);
//   evaluator.EvaluateInputs(pose);
//   const float weight = evaluator.Value(pose.inputs[0]).AsFloat();
//
// 스레드: 한 번에 한 스레드만 쓴다. 자료는 여러 계산기가 함께 읽는다.
class ROCKS_ANIMATIONGRAPH_API AnimationValueEvaluator {
public:
    explicit AnimationValueEvaluator(Allocator& allocator) noexcept
        : parameters_(allocator), results_(allocator), stamps_(allocator), states_(allocator),
          inputs_(allocator) {
    }

    // data의 프로그램으로 다시 시작한다. 파라미터는 기본값이다. 오류: data나 프로그램이 없음
    // InvalidArgument, 할당 실패. 실패하면 앞의 자료로 계속 계산한다.
    Result<void> Initialize(SharedPtr<const AnimationGraphData> data) noexcept;

    // 이번 갱신에 쓸 파라미터 전체다. 수가 프로그램과 다르면 InvalidArgument다. 실수는 유한해야
    // 한다.
    Result<void> SetParameters(Span<const AnimationValueSlot> values) noexcept;

    // 이번 갱신에 쓸 파라미터 하나다. 부르는 노드의 핀이나 게임 코드의 값이다. 계약: 값은 그
    // 파라미터의 타입이고 유한하다.
    void SetParameter(uint32 index, AnimationValueSlot value) noexcept {
        parameters_[index] = value;
    }

    // 지금 쓰는 파라미터의 값이다.
    AnimationValueSlot Parameter(uint32 index) const noexcept {
        return parameters_[index];
    }

    // 새 갱신을 시작한다. 앞 갱신에서 계산한 명령을 다시 계산하게 한다. 계약(ROCKS_ASSERT):
    // update.update는 앞의 호출에 준 것보다 크다.
    void BeginUpdate(const AnimationValueUpdate& update) noexcept;

    // 노드의 상태를 지우고 모두 처음 계산하는 것으로 만든다. 파라미터는 그대로다.
    void Reset() noexcept;

    // pose의 값 입력을 구하는 명령을 계산한다. 이번 갱신에 이미 계산한 명령은 건너뛴다.
    void EvaluateInputs(const AnimationPoseNode& pose) noexcept;

    // commands를 모두 다시 계산한다. 한 갱신에 여러 번 보는 전이 조건이 쓴다. 번호가 커지는
    // 순서여야 하고 상태가 있는 노드는 없어야 한다. machine은 조건을 가진 상태
    // 기계다(AnimationValueFrame::machine).
    void EvaluateAgain(Span<const uint32> commands, uint32 machine = NoAnimationMachine) noexcept;

    // 계산해 둔 값이다.
    AnimationValueSlot Value(AnimationValueRef ref) const noexcept;

    // 갱신 update에 있던 값이다. 진단이 읽는다. 명령의 결과는 그 갱신에 계산했을 때만 있다. 여러
    // 번 계산했으면 마지막 것이다. 이 그래프에 없는 자리면 비어 있다.
    Optional<AnimationValueSlot> ValueAt(AnimationValueRef ref, uint64 update) const noexcept;

    // 값 노드 밖에서 생긴 잘못된 계산을 함께 알린다.
    void ReportInvalid() noexcept {
        hasInvalid_ = true;
    }

    // 앞의 호출 뒤로 잘못된 계산이 있었는지 알리고 표시를 지운다.
    bool TakeInvalid() noexcept;

private:
    // machine과 transition은 AnimationValueFrame의 것이다.
    void Run(uint32 command, uint32 machine, uint32 transition) noexcept;

    SharedPtr<const AnimationGraphData> data_;
    Array<AnimationValueSlot> parameters_;
    Array<AnimationValueSlot> results_;
    // 명령마다 마지막으로 계산한 갱신의 번호다. 0은 없음이다.
    Array<uint64> stamps_;
    // 상태가 있는 노드의 상태다.
    AnimationNodeMemory states_;
    // 명령 하나의 입력을 모으는 자리다.
    Array<AnimationValueSlot> inputs_;
    AnimationValueUpdate update_;
    bool hasInvalid_ = false;
};

} // namespace rocks
