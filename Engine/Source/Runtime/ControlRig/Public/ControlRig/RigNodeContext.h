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
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

class CollisionQuery;
class ControlRigBones;
class RigAttributeAccess;
class RigConnections;
class RigConnectorCandidates;
class RigDebugOutput;
class RigProgramRunner;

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

    // 노드가 만드는 이름 하나의 길이(byte)의 상한이다.
    static constexpr usize MaxNameBytes = 255;

    RigNodeContext(const RigNodeContext&) = delete;
    RigNodeContext& operator=(const RigNodeContext&) = delete;

    const RigHierarchy& Hierarchy() const noexcept {
        return *hierarchy_;
    }

    // 밖에서 시킨 이벤트다. 그 이벤트가 부른 이벤트 안에서도 같다.
    RigEvent Event() const noexcept {
        return event_;
    }

    // 계층의 구조를 바꿀 수 있는 이벤트인지다. Initial에 쓴 값도 이때만 Current에 함께 들어간다.
    bool IsConstructing() const noexcept {
        return IsConstructionEvent(event_);
    }

    // 이번 실행이 나아가는 시간(초)이다. 0 이상이고 유한하다.
    double DeltaSeconds() const noexcept {
        return deltaSeconds_;
    }

    // World의 시간(초)이다. 이것을 읽는 노드는 RigNodeType::changesOverTime을 켠다.
    double WorldSeconds() const noexcept {
        return worldSeconds_;
    }

    // 디버그 노드가 그리는 곳이다. 없으면 nullptr이고 노드는 바로 돌아간다. RigNodeType::isDebug인
    // 노드만 쓴다.
    RigDebugOutput* Debug() const noexcept {
        return debug_;
    }

    // rig를 쓰는 메시의 뼈대다. 메시 없이 도는 rig면 nullptr이다.
    const ControlRigBones* Bones() const noexcept {
        return bones_;
    }

    // World의 충돌을 묻는 상대다. 편집기의 미리 보기처럼 World가 없으면 nullptr이다. 이것을 쓰는
    // 노드는 RigNodeType::changesOverTime을 켜고, 묻는 만큼 Spend를 부른다.
    const CollisionQuery* Collision() const noexcept {
        return collision_;
    }

    // pose의 애니메이션 속성이다. pose 없이 도는 rig면 nullptr이다. 쓰는 노드는
    // RigExecutionContext::Attributes를 쓴다.
    const RigAttributeAccess* Attributes() const noexcept {
        return attributes_;
    }

    // 이 노드가 든 모듈의 번호다(RigHierarchy의 모듈). 조립 rig의 모듈이 아니면
    // RigHierarchy::NoModule이다.
    uint32 Module() const noexcept {
        return module_;
    }

    // 이 모듈의 커넥터가 이은 것이다. 커넥터가 없는 rig면 nullptr이다.
    const RigConnections* Connections() const noexcept {
        return connections_;
    }

    // connector를 적은 곳의 커넥터가 이은 것이다. 다른 모듈에서 풀지 못한 채 온 커넥터는 이 모듈의
    // 같은 이름의 커넥터가 아니므로 nullptr이다.
    const RigConnections* ConnectionsOf(const RigElementRef& connector) const noexcept {
        return ScopeOf(connector) == module_ ? connections_ : nullptr;
    }

    // Connect 이벤트에서 고를 후보다. 다른 이벤트에서는 nullptr이고 노드는 NotAllowed를 알린다.
    const RigConnectorCandidates* Candidates() const noexcept {
        return candidates_;
    }

    // 프로그램에서 이 노드의 번호다. RigDebugOutput::Print에 준다.
    uint32 NodeIndex() const noexcept {
        return node_;
    }

    // 반복 안의 차례 번호다. 겹친 반복에서는 차례의 조합마다 다르다. 반복 밖이면 0이다. 상태를 갖는
    // 노드와, 그릴 곳이 있을 때의 isDebug인 노드에서만 센다. 다른 노드에서는 0일 수 있다.
    uint32 Iteration() const noexcept {
        return iteration_;
    }

    // 바깥 반복부터의 차례를 섞은 수다. 반복 하나면 차례 그대로이고 반복 밖이면 0이다. Iteration과
    // 달리 앞의 실행에서 몇 번 돌았는지와 상관없이 같은 차례면 같다. 차례마다 다른 씨앗을 만들 때
    // 쓴다. Iteration을 세는 노드에서만 센다.
    uint64 IterationKey() const noexcept {
        return iterationKey_;
    }

    // rig의 원점이 World의 어디인지다. 총의 조준점이나 문손잡이처럼 World의 자리로 받은 것을 rig의
    // 자리로 바꿀 때 쓴다.
    const Transform3d& RigToWorld() const noexcept {
        return rigToWorld_;
    }

    // Element 핀이 가리키는 요소의 번호다. 찾은 번호를 핀의 값에 적어 두므로 다음에는 이름을 찾지
    // 않는다. 없으면 MissingElement를 알리고 NoElement다.
    uint32 FindElement(const RigValueView& element) noexcept;

    // 종류도 본다. 다른 종류면 WrongElementKind를 알리고 NoElement다.
    uint32 FindElement(const RigValueView& element, RigElementKind kind) noexcept;

    // 배열의 원소처럼 핀 하나가 아닌 요소다. 값에 적힌 번호가 맞으면 쓰지만 새로 찾은 번호를 적지는
    // 않는다.
    uint32 FindElement(const RigElementRef& element) noexcept;

    // FindElement와 같고 없어도 알리지 않는다. 요소가 있는지를 묻는 노드가 쓴다.
    uint32 TryFindElement(const RigValueView& element) noexcept;
    uint32 TryFindElement(const RigElementRef& element) const noexcept;

    // element를 어느 모듈에서나 같은 요소를 가리키는 값으로 바꾼다(18.3절). 모듈의 그래프에 적은
    // 짧은 이름과 커넥터가 전체 이름이 된다. 찾지 못하면 키는 그대로이고, 다른 모듈에서도 이 모듈의
    // 이름으로 읽힌다. 요소의 키를 견주거나, 받은 키를 그대로 내는 노드가 쓴다. 계층에서 얻은
    // 요소는 RigHierarchy::Reference로 만들면 이미 풀린 것이다.
    RigElementRef Resolve(const RigElementRef& element) const noexcept;

    // Resolve가 값을 바꿀 수 있는지다. 거짓이면 부르지 않아도 된다.
    bool NeedsResolve() const noexcept {
        return hierarchy_->ModuleCount() != 0 || connections_ != nullptr;
    }

    // 배열 출력의 길이를 바꾼다. 늘어난 자리는 기본값이다. 거짓이면 길이가 한도를 넘거나 메모리가
    // 모자란 것이고, 오류를 이미 알렸다.
    bool Resize(const RigValueSlot& array, uint32 count) noexcept;

    // 배열의 내용을 옮긴다. 거짓이면 오류를 이미 알렸다.
    bool Copy(const RigArray& source, const RigValueSlot& target) noexcept;

    // 많은 것을 다룬 만큼을 명령의 수에 더한다(7.6절). 옮긴 64바이트마다, 견주거나 훑은 원소마다
    // 하나다. 거짓이면 이벤트의 한도를 넘은 것이다. 하던 일을 멈추고 돌아간다. 이벤트도 멈춘다.
    //
    // 배열을 다루는 노드가 부르지 않으면, 긴 배열을 반복 안에서 고치는 rig가 한도에 걸리지 않고
    // 편집기를 멈춘다.
    bool Spend(uint64 instructions) noexcept;

    // 이 호출에서만 쓰는 메모리다. 내용은 정해지지 않는다. 노드의 함수가 끝나거나 다시 부를 때까지
    // 쓴다. 인스턴스가 하나를 돌려쓰므로 전보다 클 때만 할당한다. 메모리가 모자라면 OutOfMemory를
    // 알리고 비어 있다.
    //
    // 사용 예:
    //   const Span<uint32> order = context.Scratch<uint32>(count);
    //   if (order.Size() != count) { return; }
    template <typename T>
    Span<T> Scratch(usize count) noexcept {
        static_assert(IsTriviallyCopyableV<T> && IsTriviallyDestructibleV<T> &&
                          alignof(T) <= MaxRigValueAlignment,
                      "Rig scratch memory is raw bytes");
        void* const memory = ScratchBytes(count, sizeof(T));
        return Span<T>(static_cast<T*>(memory), memory != nullptr ? count : 0);
    }

    // 이름의 글자다. 받은 것을 갖고 있는 동안 유효하다. 빈 이름의 글자는 비어 있다. 이름 풀의
    // 잠금을 지나므로 매 프레임 많이 부르지 않는다. 오류: 다른 풀의 이름이면 StaleHandle.
    Result<NameLease> NameText(Name name) noexcept;

    // 요소 이름의 글자다. NameText와 달리 인스턴스가 기억해 두므로 요소를 모두 훑는 노드가 쓴다.
    // 계층의 구조가 바뀌거나 이 함수를 다시 부를 때까지 유효하다. 실패하면 오류를 알리고 비어 있다.
    StringView ElementText(uint32 element) noexcept;

    // 글자로 이름을 만든다(10.7절). 비어 있으면 빈 이름이다. 실패하면 오류를 알리고 빈 이름이다:
    // MaxNameBytes보다 길거나 새로 만들 수 있는 이름의 한도에 닿으면 LimitExceeded, UTF-8이
    // 아니거나
    // "_7"처럼 이름이 될 수 없는 글이면 InvalidValue.
    //
    // 이미 있는 이름은 한도에 세지 않는다. 이름은 지워지지 않으므로 프레임마다 다른 글을 만들지
    // 않는다.
    // element는 오류와 함께 알릴 요소다.
    Name MakeName(StringView text, const RigElementKey& element = RigElementKey()) noexcept;

    // MakeName과 같고, 이름의 글이 대소문자까지 text와 같다. MakeName은 이미 있는 이름이 대소문자만
    // 다르면 그것을 준다. 이름이 아니라 글을 옮길 때 쓴다. 풀의 잠금을 한 번 더 지난다.
    Name MakeExactName(StringView text, const RigElementKey& element = RigElementKey()) noexcept;

    // MakeName과 같고 오류를 알리지 않는다. 이름이 되지 못해도 괜찮은 글에 쓴다. 오류:
    // CapacityExceeded(길거나 한도에 닿음), InvalidArgument(이름이 될 수 없는 글), OutOfMemory.
    Result<Name> TryMakeName(StringView text) noexcept;

    // 노드가 일을 하지 못했음을 알린다. 실행은 이어진다. 한 번 부를 때 여러 번 알려도 된다. 요소를
    // 다루다 실패했으면 그 요소의 키를 준다. 같은 오류를 여러 번 알리면 처음 요소만 남는다.
    //
    // 사용 예:
    //   context.Fail(RigNodeError::NotFinite, context.Hierarchy().Key(bone));
    void Fail(RigNodeError error, const RigElementKey& element = RigElementKey()) noexcept;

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

    // stateUse가 Cache인 노드의 기억이다. 메모리를 얻지 못했으면 nullptr이고, 노드는 기억 없이
    // 계산한다. IsFirstRun이 참이면 모든 바이트가 0이다.
    template <typename T>
    T* Cache() const noexcept {
        static_assert(IsTriviallyCopyableV<T> && IsTriviallyDestructibleV<T>,
                      "Rig node state is moved as bytes and never destroyed");
        ROCKS_ASSERT(sizeof(T) == stateSize_);
        return static_cast<T*>(state_);
    }

    // 요소나 표본의 수만큼 이어지는 배열이다. State<T>에 딸린다: 반복의 차례마다 따로 있고, 상태가
    // 처음부터 시작하면 이것도 0이다. stateSize가 있는 노드만 부른다.
    //
    // owner는 누구의 기억인지다. 요소 키들의 해시를 준다. count나 owner가 앞과 다르면 State<T>와 이
    // 배열을 모두 0으로 채우고 isNew가 참이다. 수만 같은 다른 사슬이 앞 사슬의 속도를 이어받지 않게
    // 하려는 것이다. 한 노드가 한 번 도는 동안 한 번만, State<T>를 고치기 전에 부른다.
    //
    // 메모리가 모자라면 OutOfMemory를, 노드의 한도(RigProgramRunner::MaxNodeHistoryBytes)나
    // 인스턴스의 한도를 넘으면 LimitExceeded를 알리고 비어 있다. stateUse가 Cache면 알리지 않는다.
    // count가 0이어도 비어 있고, 이때는 늘 isNew가 참이다.
    //
    // 사용 예(본마다 앞 프레임의 속도를 기억하는 노드):
    //   bool isNew = false;
    //   const Span<Vec3d> velocities = context.History<Vec3d>(bones.Size(), owner, isNew);
    //   if (velocities.Size() != bones.Size()) { return; }
    //   if (isNew) { context.State<SpringState>().remaining = 0.0; }
    template <typename T>
    Span<T> History(usize count, uint64 owner, bool& isNew) noexcept {
        static_assert(IsTriviallyCopyableV<T> && IsTriviallyDestructibleV<T> &&
                          alignof(T) <= MaxRigValueAlignment,
                      "Rig node history is moved as bytes and never destroyed");
        void* const memory = HistoryBytes(count, sizeof(T), owner, isNew);
        return Span<T>(static_cast<T*>(memory), memory != nullptr ? count : 0);
    }

    // 상태를 방금 0으로 채웠는지다. 처음 실행했거나, Continuous인 상태를 갖고 바로 앞 실행에서 이
    // 노드를 건너뛰었다.
    bool IsFirstRun() const noexcept {
        return isFirstRun_;
    }

protected:
    RigNodeContext() noexcept = default;
    ~RigNodeContext() noexcept = default;

    RigHierarchy* hierarchy_ = nullptr;
    RigAttributeAccess* attributes_ = nullptr;
    RigConnectorCandidates* candidates_ = nullptr;

private:
    friend class RigProgramRunner;

    uint32 FindUnknownElement(const RigElementRef& element) const noexcept;

    // element의 key를 읽는 모듈이다.
    uint32 ScopeOf(const RigElementRef& element) const noexcept {
        return element.scope == RigElementRef::RunningModule ? module_ : element.scope;
    }

    // 요소를 찾지 못한 까닭을 알린다.
    void FailToFind(const RigElementRef& element) noexcept;
    Result<Name> FindOrMakeName(StringView text, bool isExact) noexcept;
    // 실패했으면 오류를 알리고 빈 이름이다.
    Name Reported(const Result<Name>& name, const RigElementKey& element) noexcept;
    // 넘치거나 할당하지 못하면 오류를 알리고 nullptr이다. count가 0이면 nullptr이다.
    void* ScratchBytes(usize count, usize size) noexcept;
    // 얻지 못하면 nullptr이다.
    void* HistoryBytes(usize count, usize size, uint64 owner, bool& isNew) noexcept;

    RigProgramRunner* runner_ = nullptr;
    RigDebugOutput* debug_ = nullptr;
    const ControlRigBones* bones_ = nullptr;
    const CollisionQuery* collision_ = nullptr;
    const RigConnections* connections_ = nullptr;
    uint32 module_ = RigHierarchy::NoModule;
    // 이벤트에 남은 명령의 수다.
    uint64 remaining_ = 0;
    // 계층을 훑은 수 가운데 명령으로 센 것이다.
    uint64 countedVisits_ = 0;
    // 명령의 한도를 넘어 이벤트를 멈춘다.
    bool isOutOfInstructions_ = false;
    // 실행기가 노드를 부르기 전에 채운다. 한 번의 호출에서 난 오류의 bit이다.
    void* state_ = nullptr;
    double deltaSeconds_ = 0.0;
    double worldSeconds_ = 0.0;
    Transform3d rigToWorld_;
    uint64 iterationKey_ = 0;
    uint32 stateSize_ = 0;
    uint32 node_ = 0;
    uint32 iteration_ = 0;
    uint32 errors_ = 0;
    // 오류마다 처음 알린 요소다. bit이 켜진 것만 뜻이 있다.
    RigElementKey failedElements_[RigNodeErrorCount];
    RigEvent event_ = RigEvent::Forward;
    bool isFirstRun_ = false;
};

} // namespace rocks
