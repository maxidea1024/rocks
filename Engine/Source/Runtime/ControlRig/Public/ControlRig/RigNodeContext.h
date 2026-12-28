#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigEvent.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeError.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Assert.h>

namespace rocks {

// 노드의 함수가 받는 문맥이다(Docs/Design/ControlRig 7.2절). 값 노드는 이것으로 계층을 읽기만 한다.
// 함수가 끝나면 쓰지 못한다.
//
// 사용 예(본 하나의 자리를 읽는 노드):
//   void EvaluatePlace(RigNodeContext& context, const void*, Span<const RigValueView> inputs,
//                      Span<const RigValueSlot> outputs) noexcept {
//       const uint32 bone = context.FindElement(inputs[0], RigElementKind::Bone);
//       if (bone != RigHierarchy::NoElement) {
//           outputs[0].Get<Vec3d>() =
//               context.Hierarchy().Transform(bone, RigSpace::Global).translation;
//       }
//   }
class ROCKS_CONTROLRIG_API RigNodeContext {
public:
    // 배열 하나의 길이의 상한이다.
    static constexpr uint32 MaxArrayCount = RigArray::MaxCount;

    RigNodeContext(const RigNodeContext&) = delete;
    RigNodeContext& operator=(const RigNodeContext&) = delete;

    const RigHierarchy& Hierarchy() const noexcept {
        return *hierarchy_;
    }

    // 밖에서 시킨 이벤트다. 그 이벤트가 부른 이벤트 안에서도 같다.
    RigEvent Event() const noexcept {
        return event_;
    }

    // 이번 실행이 나아가는 시간(초)이다. 0 이상이고 유한하다.
    double DeltaSeconds() const noexcept {
        return deltaSeconds_;
    }

    // Element 핀이 가리키는 요소의 번호다. 찾은 번호를 핀의 값에 적어 두므로 다음에는 이름을 찾지
    // 않는다. 없으면 MissingElement를 알리고 NoElement다.
    uint32 FindElement(const RigValueView& element) noexcept;

    // 종류도 본다. 다른 종류면 WrongElementKind를 알리고 NoElement다.
    uint32 FindElement(const RigValueView& element, RigElementKind kind) noexcept;

    // 배열의 원소처럼 핀 하나가 아닌 요소다. 값에 적힌 번호가 맞으면 쓰지만 새로 찾은 번호를 적지는
    // 않는다.
    uint32 FindElement(const RigElementRef& element) noexcept;

    // 배열 출력의 길이를 바꾼다. 늘어난 자리는 기본값이다. 거짓이면 길이가 한도를 넘거나 메모리가
    // 모자란 것이고, 오류를 이미 알렸다.
    bool Resize(const RigValueSlot& array, uint32 count) noexcept;

    // 배열의 내용을 옮긴다. 거짓이면 오류를 이미 알렸다.
    bool Copy(const RigArray& source, const RigValueSlot& target) noexcept;

    // 노드가 일을 하지 못했음을 알린다. 실행은 이어진다. 한 번 부를 때 여러 번 알려도 된다.
    void Fail(RigNodeError error) noexcept;

    // 프레임을 넘는 이 노드의 상태다. T는 서술의 stateSize와 stateAlign을 정한 타입이다. 반복
    // 안에서는 차례마다 다른 상태다. 처음에는 모든 바이트가 0이다. T의 생성자는 돌지 않으므로 0인
    // Quatd는 항등이 아니다. 자리가 늘면 바이트로 옮긴다.
    template <typename T>
    T& State() const noexcept {
        static_assert(IsTriviallyCopyableV<T> && IsTriviallyDestructibleV<T>,
                      "Rig node state is moved as bytes and never destroyed");
        ROCKS_ASSERT(state_ != nullptr && sizeof(T) == stateSize_);
        return *static_cast<T*>(state_);
    }

    // 상태를 방금 0으로 채웠는지다. 처음 실행했거나, 바로 앞 실행에서 이 노드를 건너뛰었다.
    bool IsFirstRun() const noexcept {
        return isFirstRun_;
    }

protected:
    RigNodeContext() noexcept = default;
    ~RigNodeContext() noexcept = default;

    RigHierarchy* hierarchy_ = nullptr;

private:
    friend class RigProgramRunner;

    // 실행기가 노드를 부르기 전에 채운다. 한 번의 호출에서 난 오류의 bit이다.
    void* state_ = nullptr;
    double deltaSeconds_ = 0.0;
    uint32 stateSize_ = 0;
    uint32 errors_ = 0;
    RigEvent event_ = RigEvent::Forward;
    bool isFirstRun_ = false;
};

} // namespace rocks
