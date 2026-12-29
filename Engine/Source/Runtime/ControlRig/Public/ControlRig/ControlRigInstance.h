#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigEventTarget.h>
#include <ControlRig/ControlRigInstanceOptions.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigEvent.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeFailure.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>

namespace rocks {

// rig 하나를 캐릭터 하나에 쓰는 상태다(Docs/Design/ControlRig 11.3절). 계층의 사본, 변수, 노드의
// 상태를 갖는다. World와 애니메이션을 모른다. pose와 주고받는 것은 RigPoseTransfer가 한다.
//
// 한 번에 한 스레드만 쓴다. 이름 풀은 인스턴스보다 오래 산다.
//
// 사용 예:
//   ControlRigInstance rig(allocator);
//   if (auto bound = rig.Bind(data, bones); !bound) { return bound; }
//   if (const uint32 speed = rig.FindVariable(speedName); speed != RigProgram::NoIndex) {
//       rig.Variable(speed).Get<double>() = 120.0;
//   }
//
//   RigExecuteInput input;
//   input.deltaSeconds = deltaSeconds;
//   const RigExecuteResult result = rig.Execute(RigEvent::Forward, input);
//   rig.LogNewFailures();
class ROCKS_CONTROLRIG_API ControlRigInstance {
public:
    explicit ControlRigInstance(Allocator& allocator) noexcept;
    ~ControlRigInstance() noexcept;

    ControlRigInstance(const ControlRigInstance&) = delete;
    ControlRigInstance& operator=(const ControlRigInstance&) = delete;

    // rig를 연결하고 만들기를 예약한다. 변수는 기본값이고 컨트롤은 처음 값이다. bones는 rig를 쓸
    // 메시의 뼈대이고, 메시 없이 돌면 비운다. 오류: OutOfMemory. 그때는 앞의 연결이 남는다.
    Result<void> Bind(const SharedPtr<const ControlRigData>& rig,
                      const SharedPtr<const ControlRigBones>& bones,
                      const ControlRigInstanceOptions& options = {}) noexcept;

    bool IsBound() const noexcept {
        return body_ != nullptr;
    }

    // 아래는 모두 연결한 뒤에만 부른다(ROCKS_ASSERT).

    const ControlRigData& Rig() const noexcept;

    // 변수의 번호다. 없으면 RigProgram::NoIndex다. 조립 rig면 모듈의 변수도 찾는다. 예:
    // arm_l/speed. 번호는 ControlRigData::Variable의 것이다.
    uint32 FindVariable(Name name) const noexcept;

    // 변수의 자리다. ControlRigData::ReceivesValue인 변수에 쓴 값은 다음 이벤트 앞에 덮인다. 다음
    // Bind까지 유효하다. 만들기에서 읽는 변수를 바꿨으면 RequestConstruction을
    // 부른다.
    RigValueSlot Variable(uint32 variable) noexcept;
    RigValueView Variable(uint32 variable) const noexcept;

    // 변수에서 읽은 요소의 키를 전체 이름으로 푼다. 모듈의 변수에는 그 모듈에서만 뜻이 있는 짧은
    // 이름이나 커넥터가 들어 있을 수 있다(18.3절). 풀지 못하면 그대로다. 보통 rig에서도 그대로다.
    //
    // 사용 예:
    //   const RigElementRef& target = rig.Variable(index).Get<RigElementRef>();
    //   const uint32 element = rig.Hierarchy().Find(rig.ResolveKey(index, target));
    //
    // 요소를 변수에 쓸 때는 Hierarchy().Reference(element)를 쓴다. 이름만 쓰면 변수를 가진 모듈의
    // 짧은 이름을 먼저 본다.
    RigElementKey ResolveKey(uint32 variable, const RigElementRef& element) const noexcept;

    // 컨트롤의 지금 값을 정한다. type은 value를 만든 종류다. 만들기를 기다리는 동안 준 값은
    // 기억했다가 만든 뒤에 넣는다. 그때도 없거나 종류가 다르면 버리고 LogNewFailures가 알린다.
    //
    // 오류: NotFound, TypeMismatch, InvalidArgument(유한하지 않음), OutOfMemory.
    //
    // 사용 예:
    //   (void)rig.SetControlValue(handName, RigControlType::Position,
    //                             RigControlValue::FromVec3(target));
    Result<void> SetControlValue(Name control, RigControlType type,
                                 const RigControlValue& value) noexcept;

    // 다음에 실행하기 전에 다시 만들게 한다. 변수는 그대로이고, 처음 값과 다른 컨트롤은 그 값을
    // 지킨다.
    void RequestConstruction() noexcept;

    // 만들기를 기다리는지다. 다음 ConstructIfRequested나 Execute가 요소의 번호를 바꾼다.
    bool IsConstructionRequested() const noexcept;

    // 예약된 만들기를 한다. 예약이 없으면 바로 돌아간다. 거짓이면 rig를 쓸 수 없다: 메모리가
    // 모자랐거나(노드가 모자랐을 때도 같다. 다음에 다시 한다) 명령의 한도에 걸렸다(다시 요청하거나
    // 한도를 올릴 때까지 하지 않는다).
    bool ConstructIfRequested(const RigExecuteInput& input) noexcept;

    // 만들기가 명령의 한도에 걸려 멈춘 채인지다.
    bool IsConstructionStopped() const noexcept;

    // 만들 때마다 다른 수다. 요소의 번호를 기억한 쪽이 다시 찾을 때를 안다. 만든 적이 없거나 마지막
    // 만들기가 도중에 실패했으면 0이다. 그때는 계층이 온전하지 않으므로 요소를 쓰지 않는다.
    // 만들기를 요청만 했으면 앞의 수다.
    uint64 ConstructionSerial() const noexcept;

    // name은 Named에만 쓴다. Forward는 PreForward와 PostForward만 있어도 참이고, Construction은
    // PostConstruction만 있어도 참이다. 조립 rig면 어느 모듈에 있어도 참이다.
    bool HasEvent(RigEvent event, Name name = Name()) const noexcept;

    // 이벤트 하나를 끝까지 실행한다. Forward는 PreForward, Forward, PostForward를 차례로 돌고, 셋이
    // 명령의 한도 하나를 나눠 쓴다. event는 Named보다 앞의 것이다. 예약된 만들기를 먼저 한다. rig에
    // 없는 이벤트면 아무 일도 하지 않고 isComplete가 참이다. 쓸 수 없는 rig면 거짓이다.
    // Construction이면 다시 만든다. 조립 rig면 단계마다 모든 모듈을 차례로 돈다. 다만 Interaction은
    // input의 draggedControls를 가진 모듈만 돈다. input의 bones는 이 인스턴스의 것으로 바꾼다.
    // 로그는 적지 않는다.
    RigExecuteResult Execute(RigEvent event, const RigExecuteInput& input) noexcept;
    // 이름을 붙인 이벤트다. 조립 rig면 그 이름을 가진 모든 모듈이 차례로 돈다.
    RigExecuteResult Execute(Name event, const RigExecuteInput& input) noexcept;
    // target의 모듈만 돈다. 모듈이 없으면 위와 같다. 받는 변수는 다른 모듈의 것까지 옮긴다.
    RigExecuteResult Execute(const ControlRigEventTarget& target,
                             const RigExecuteInput& input) noexcept;

    // 프레임을 잇는 상태(RigStateUse::Continuous)만 처음부터 하게 한다. 한동안 쉬었거나 순간
    // 이동했을 때 부른다.
    void InterruptState() noexcept;
    // 난수의 차례까지 모든 상태를 처음부터 하게 한다.
    void ResetSimulation() noexcept;

    // 연결한 때로 되돌린다: 변수는 기본값, 컨트롤은 처음 값이고 만들기를 예약한다. 오류:
    // OutOfMemory. 그때는 변수의 일부만 되돌아갔을 수 있다. 다시 부르면 된다.
    Result<void> Reset() noexcept;

    // source와 같은 상태로 만든다. 다음 실행의 결과가 같다. 같은 rig와 뼈대에 이어져 있지 않으면
    // 먼저 잇는다. 커진 것이 없으면 두 번째부터 할당하지 않는다. 오류: OutOfMemory. 그때는 다시
    // 옮기거나 이을 때까지 쓰지 않는다.
    Result<void> CopyFrom(const ControlRigInstance& source) noexcept;

    // --- 편집기가 커넥터를 이을 곳을 찾을 때(18.8절) ---
    //
    // 사용 예(module의 커넥터 하나의 후보를 고른다):
    //   const RigExecuteResult built = rig.ConstructUntil(module, RigEvent::Construction, input);
    //   if (!built.isComplete) { return Failed(built); }
    //   candidates.Begin(connector);
    //   ... rig.Hierarchy()의 요소를 걸러 candidates에 넣는다 ...
    //   const RigExecuteResult ran = rig.Connect(candidates, input);

    // 조립 rig를 module의 event 바로 앞까지만 만든다. module은 ControlRigData::modules의 번호이고
    // event는 만들기 이벤트다: isAfterConstruction인 커넥터면 PostConstruction, 아니면
    // Construction이다. 그때의 계층에는 그 커넥터에 이을 수 있는 요소와 module 자신의 요소만 있다.
    //
    // isComplete가 거짓이면 쓸 수 없다: 메모리가 모자랐거나(isOutOfMemory) 명령의 한도에 걸렸다. 이
    // 뒤에 이벤트를 돌면 처음부터 다시 만든다.
    RigExecuteResult ConstructUntil(uint32 module, RigEvent event,
                                    const RigExecuteInput& input) noexcept;

    // ConstructUntil이 멈춘 자리에서 그 모듈의 Connect 이벤트를 돈다. 그래프가 candidates에서
    // 후보를 빼고 기본 대상을 고른다. 그 이벤트가 없으면 아무 일도 하지 않는다. 노드의 오류는
    // 로그에 적는다. ConstructUntil이 끝난 바로 뒤에만 부른다(ROCKS_ASSERT).
    RigExecuteResult Connect(RigConnectorCandidates& candidates,
                             const RigExecuteInput& input) noexcept;

    RigHierarchy& Hierarchy() noexcept;
    const RigHierarchy& Hierarchy() const noexcept;

    // 앞에서 알린 뒤 새로 난 오류를 로그에 적는다. 모듈, 노드, 오류의 종류마다 연결 한 번에 한
    // 번이다. 다시 만들어도 되풀이하지 않는다.
    void LogNewFailures() noexcept;

private:
    struct Body;

    // 만들기가 멈추는 곳이다: module의 event 바로 앞.
    struct ConstructionEnd {
        RigEvent event = RigEvent::Construction;
        uint32 module = 0;
    };

    // only가 있으면 그 모듈만 돈다.
    RigExecuteResult ExecuteEvent(RigEvent event, Name name, const RigExecuteInput& input,
                                  uint32 only = RigHierarchy::NoModule) noexcept;
    // 만들기를 처음부터 시작할 수 있게 비우고 바탕의 계층을 넣는다. 거짓이면 메모리가 모자라다.
    bool BeginConstruction() noexcept;
    // 만들었는지를 보지 않고 event가 뜻하는 이벤트들을 돈다. end가 있으면 거기서 멈춘다.
    RigExecuteResult RunSteps(RigEvent event, Name name, const RigExecuteInput& input,
                              const ConstructionEnd* end = nullptr,
                              uint32 only = RigHierarchy::NoModule) noexcept;

    // 로그에 적을 이름이다. 얻지 못하면 비어 있다.
    NameLease NameText(Name name) const noexcept;
    void LogFailures(Span<const RigNodeFailure> failures) noexcept;

    Allocator& allocator_;
    SharedPtr<const ControlRigData> rig_;
    SharedPtr<const ControlRigBones> bones_;
    ControlRigInstanceOptions options_;
    UniquePtr<Body> body_;
};

} // namespace rocks
