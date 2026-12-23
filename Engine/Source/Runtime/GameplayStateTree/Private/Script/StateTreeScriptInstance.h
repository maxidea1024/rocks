#pragma once

#include "StateTreeScriptNodeSetup.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeBase.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeLease.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>
#include <World/World.h>

namespace rocks {

class StateTreeScriptHost;
struct StateTreeParameterRef;

// 스크립트 재정의를 부른 결과다(Docs/Design/StateTree 13.6절).
enum class StateTreeScriptCall : uint8 {
    // 재정의가 없다. 정상이다.
    NotOverridden,
    Called,
    // 재정의가 있을 수 있지만 부르지 못했다(Warning을 남겼다).
    Failed
};

// 스크립트 노드의 World 객체 하나와 그 값이 오가는 길이다(UE instance data 객체 —
// Docs/Design/StateTree 13.4·13.5절). 노드의 data가 쥐고, 없어질 때 객체도 없앤다.
//
// 스레드: World 게임 스레드 전용이다. World보다 먼저 없어진다.
class StateTreeScriptInstance {
public:
    // inputs를 모두 쓴 객체를 만든다(필드 초기값 뒤, 첫 호출 전에 쓴다). 실패하면 null이고,
    // report가 참이면 Error를 남긴다. outputs는 없으면 null이다.
    static SharedPtr<StateTreeScriptInstance>
    Make(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
         const StateTreeScriptNodeSetup& setup, const PropertyBag& inputs,
         const PropertyBag* outputs, bool report) noexcept;

    // World에 등록된 클래스의 revision이다. 없으면 0이다.
    static uint32 ClassRevision(const StateTreeExecutionContext& context, TypeId type) noexcept;

    // Make만 쓴다.
    StateTreeScriptInstance(World& world, Allocator& allocator) noexcept;
    ~StateTreeScriptInstance();
    StateTreeScriptInstance(const StateTreeScriptInstance&) = delete;
    StateTreeScriptInstance& operator=(const StateTreeScriptInstance&) = delete;

    ObjectHandle Handle() const noexcept {
        return root_.Handle();
    }

    // 객체가 지금 노드의 문맥으로 이어 가게 한다. Unbind한 뒤의 FinishTask는 무시된다.
    void Bind(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              const StateTreeScriptHost& host) noexcept;
    // Bind와 같지만 노드를 평가하는 동안이다. Unbind할 때까지 context로 바로 부른다.
    void BindEvaluation(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                        const StateTreeScriptHost& host) noexcept;
    void Unbind() noexcept;

    // inputs를 객체에 쓴다. setup이 null이 아니면 그 노드에서 binding이 걸린 것만 쓴다. 하나라도
    // 쓰지 못하면 나머지를 쓰고 Warning을 한 번 남긴 뒤 거짓이다.
    bool WriteInputs(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                     const PropertyBag& inputs, const StateTreeScriptNodeSetup* setup) noexcept;

    // 객체의 필드를 outputs로 읽는다. 읽지 못한 것은 앞의 값이 남고 Warning을 한 번 남긴다.
    void ReadOutputs(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                     PropertyBag& outputs) noexcept;

    // 노드 references에서 name의 번호다. 없으면 NoReference다. 컴파일한 이름으로 찾는다.
    static constexpr usize NoReference = IndexNone;
    usize FindReference(StringView name) const noexcept;

    // index번 reference가 가리키는 자리와 같은 이름의 필드 사이를 옮긴다(13.11절). 옮겼으면 참이다.
    // 자리가 지금 없으면 알리지 않고, 그 밖의 실패는 Warning을 남긴다.
    bool ReadReference(StateTreeExecutionContext& context, const StateTreeParameterRef& reference,
                       usize index) noexcept;
    bool WriteReference(StateTreeExecutionContext& context, const StateTreeParameterRef& reference,
                        usize index) noexcept;

    // 객체가 기다리는 스크립트 비동기를 취소한다.
    void CancelPending() noexcept;

    // functionIndex번 재정의를 부른다. invoke(T&)가 생성 호출 helper를 불러 그
    // ScriptCallOutcome을 돌려준다. name은 로그에 쓴다.
    template <class T, class Invoke>
    StateTreeScriptCall Call(const StateTreeExecutionContext& context,
                             const StateTreeRuntimeNode& node,
                             const StateTreeScriptNodeSetup& setup, usize functionIndex,
                             StringView name, Invoke&& invoke) noexcept {
        StateTreeScriptCall result = StateTreeScriptCall::Failed;
        ErrorCode reason = ErrorCode::NotReady;
        const auto borrowed = world_.With<T>(Handle(), [&](T& object) noexcept {
            const ScriptOverrideCheck check =
                QueryScriptOverride(object, setup.functions[functionIndex]);
            if (check == ScriptOverrideCheck::NotOverridden) {
                result = StateTreeScriptCall::NotOverridden;
            } else if (check == ScriptOverrideCheck::Overridden) {
                const auto outcome = invoke(object);
                result = outcome.called ? StateTreeScriptCall::Called : StateTreeScriptCall::Failed;
                reason = outcome.reason;
            }
        });
        if (!borrowed) {
            reason = borrowed.Error();
        }

        ReportCall(context, node, functionIndex, name, result, reason);
        return result;
    }

    // 스크립트가 돌려준 오류를 한 번 알린다. 성공(None)하면 다시 알릴 수 있다.
    void ReportResult(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                      StringView name, ErrorCode error) noexcept;

private:
    // 한 방향의 길들이다. type과 layout은 길이 가리키는 등록과 배치를 붙잡는다.
    struct Side {
        explicit Side(Allocator& allocator) noexcept : links(allocator) {
        }

        void Clear() noexcept {
            links.Clear();
            type = TypeLease();
            layout = TypeLease();
            unlinked = Guid{};
            unlinkedError = ErrorCode::None;
        }

        TypeLease type;
        TypeLease layout;
        Array<PropertyBagObjectLink> links;
        // type의 필드에 잇지 못한 첫 멤버와 그 까닭이다. 없으면 None이다.
        Guid unlinked;
        ErrorCode unlinkedError = ErrorCode::None;
        // 옮기지 못했다고 알렸는지다. 고쳐지면 지운다.
        bool reported = false;
    };

    Result<void> Create(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                        const StateTreeScriptNodeSetup& setup, const PropertyBag& inputs,
                        const PropertyBag* outputs, bool report) noexcept;
    // type의 필드와 bag의 멤버를 side에 잇는다. 맞지 않는 멤버가 있으면 나머지를 잇고 그 첫 까닭을
    // 돌려준다(failed는 이름이다). 할당에 실패하면 side는 빈다.
    Result<void> Link(Side& side, const TypeLease& type, const PropertyBag& bag, bool toObject,
                      StringView& failed) noexcept;
    // side에 잇지 못한 멤버가 있으면 그 까닭이다.
    static Result<void> Unlinked(const Side& side, const PropertyBag& bag,
                                 StringView& failed) noexcept;
    // 스크립트를 다시 적용해 객체의 클래스가 바뀌었으면 다시 잇는다.
    Result<void> Relink(Side& side, const PropertyBag& bag, bool toObject,
                        StringView& failed) noexcept;
    // setup이 null이 아니면 그 노드에서 binding이 걸린 것만 쓴다.
    Result<void> WriteAll(ObjectHandle object, const PropertyBag& inputs,
                          const StateTreeScriptNodeSetup* setup, StringView& failed) noexcept;
    // references_의 멤버 desc와 객체의 필드 사이를 옮긴다.
    Result<void> MoveReference(const StateTreeExecutionContext& context, Side& side,
                               const PropertyBagPropertyDesc& desc, bool toObject) noexcept;
    // type의 필드와 bag의 멤버 하나를 잇는 길이다.
    Result<PropertyBagObjectLink> MakeLink(const TypeLease& type, const PropertyBag& bag,
                                           const PropertyBagPropertyDesc& desc,
                                           bool toObject) const noexcept;
    void BindCall(const StateTreeExecutionContext& context, StateTreeExecutionContext* evaluation,
                  const StateTreeRuntimeNode& node, const StateTreeScriptHost& host) noexcept;
    // 값을 옮긴 결과다. 처음 실패한 때만 Warning을 남긴다.
    void ReportMove(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                    Side& side, StringView member, const Result<void>& moved) noexcept;
    void ReportCall(const StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                    usize functionIndex, StringView name, StateTreeScriptCall result,
                    ErrorCode reason) noexcept;

    World& world_;
    RootRef<Object> root_;
    Side inputs_;
    Side outputs_;
    // property ref의 임시 값과, 그것을 필드에 쓰는 길과 필드에서 읽는 길이다.
    PropertyBag references_;
    Side fromReferences_;
    Side toReferences_;
    // 알린 것이다. 고쳐지면 지운다.
    uint32 failedCalls_ = 0;
    bool failedResult_ = false;
};

} // namespace rocks
