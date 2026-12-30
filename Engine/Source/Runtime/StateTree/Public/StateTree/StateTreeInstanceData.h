#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeActiveListeners.h>
#include <StateTree/Execution/StateTreeBroadcast.h>
#include <StateTree/Execution/StateTreeDelayedTransition.h>
#include <StateTree/Execution/StateTreeEventQueue.h>
#include <StateTree/Execution/StateTreeExecutionFrame.h>
#include <StateTree/Execution/StateTreeExecutionState.h>
#include <StateTree/Execution/StateTreeInstanceAnchor.h>
#include <StateTree/Execution/StateTreeInstanceTree.h>
#include <StateTree/Execution/StateTreeLinkedOverride.h>
#include <StateTree/Execution/StateTreeLinkedOverrideEntry.h>
#include <StateTree/Execution/StateTreeScheduledTickRequests.h>
#include <StateTree/Execution/StateTreeScopeBuffer.h>
#include <StateTree/Execution/StateTreeSelectionCandidate.h>
#include <StateTree/Execution/StateTreeTemplateRuntime.h>
#include <StateTree/Execution/StateTreeTickReason.h>
#include <StateTree/StateTreeInstanceValue.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class StateTreeDebugObserver;
class StateTreeDebugPhaseScope;
class StateTreeExecutionContext;
class StateTreeTickScheduler;

namespace tags {
class TagDictionary;
}

// StateTree 실행 상태다(UE FStateTreeInstanceData — Docs/Design/StateTree 3.8·4.3절). 컴포넌트가
// 가지고 StateTreeExecutionContext가 빌려 실행한다. template, 실행 상태, 실행 tree와 전역 자리,
// frame, 활성 자리, 평가 범위 버퍼, 노드의 실행 runtime data를 가진다. 자리 값은
// StateTreeDataHandle로 읽는다.
//
// 사용 예:
//   StateTreeInstanceData data(allocator);
//   if (auto made = data.Initialize(templ); !made) { return made; }
//   StateTreeExecutionContext(data).Start();
//   auto* value = static_cast<MyInstance*>(data.GetMutable(node.InstanceDataHandle()));
//
// 스레드: 가진 쪽 스레드 전용이다.
class ROCKS_STATETREE_API StateTreeInstanceData {
public:
    explicit StateTreeInstanceData(Allocator& allocator) noexcept;
    ~StateTreeInstanceData() noexcept;
    StateTreeInstanceData(const StateTreeInstanceData&) = delete;
    StateTreeInstanceData& operator=(const StateTreeInstanceData&) = delete;

    // templ을 쥐고 실행 상태를 초기값으로 둔다(앞 상태는 먼저 Reset한다). 자리는 Start가
    // 만든다(SRD25). 오류: 빈 templ InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> Initialize(SharedPtr<const StateTreeTemplate> templ) noexcept;

    // 다른 실행의 노드가 나란히 돌릴 실행을 준비한다(UE FStartParameters::SharedEventQueue —
    // Docs/Design/StateTree 11.16절). parent는 그 노드 콜백이 받은 문맥이고, 그 instance data가 이
    // data의 host다. 맨 위 host의 event 대기열·연결 template·override 표를 함께 쓰므로
    // AddLinkedTemplate과 SetLinkedOverrides는 맨 위 host에 부른다. host는 이 data보다 오래 살아야
    // 한다. 노드의 instance에 두면 저절로 그렇다. 오류: 빈 templ이나 parent가 이 data 위에서 도는
    // 문맥이면 InvalidArgument, parent의 data가 Initialize 전이면 NotReady(뒤의 둘은 이 data를
    // 그대로 둔다), 할당 실패 OutOfMemory.
    //
    // 사용 예(task 노드의 EnterState):
    //   if (auto made = child.Initialize(templ, context); !made) { ... }
    //   StateTreeExecutionContext childContext(context, child);
    //   return childContext.Start();
    Result<void> Initialize(SharedPtr<const StateTreeTemplate> templ,
                            const StateTreeExecutionContext& parent) noexcept;

    // 모든 자리를 소멸하고 template을 놓는다. 이 data의 약한 실행 문맥은 모두 무효가 된다. 실행
    // 중(노드 콜백 안)에 부르면 안 된다.
    void Reset() noexcept;

    const StateTreeTemplate* Template() const noexcept {
        return template_.Get();
    }

    // LinkedAsset 상태가 부를 에셋의 template을 넣는다(Docs/Design/StateTree 10.10절). 실행 중에는
    // 만들지 않으므로 Start 전에 LinkedAssets()를 따라가며 모두 넣는다. 같은 에셋을 다시 넣으면
    // 바꾼다 — 이미 도는 것은 옛 template을 계속 쓰고 다음에 부를 때부터 새것을 쓴다.
    // Initialize와 Reset이 비우고 Stop은 그대로 둔다. 오류: 빈 templ이나 host가 있는 data
    // InvalidArgument, Initialize 전 NotReady, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   for (ObjectHandle asset : data.Template()->LinkedAssets()) {
    //       if (auto added = data.AddLinkedTemplate(FindTemplate(asset)); !added) { return added; }
    //   }
    Result<void> AddLinkedTemplate(SharedPtr<const StateTreeTemplate> templ) noexcept;
    // 넣어 둔 목록 전체를 templates로 바꾼다. 빠진 에셋의 template은 놓는다. 부를 에셋이 자주
    // 바뀌는 쪽이 옛것을 쌓지 않으려고 쓴다. 같은 에셋이 둘이면 뒤의 것이다. 오류(앞의 목록
    // 그대로)와 이미 도는 것의 뜻은 위와 같다.
    //
    // 사용 예:
    //   if (auto set = data.SetLinkedTemplates(templates.View()); !set) { return set; }
    Result<void>
    SetLinkedTemplates(Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept;

    // LinkedAsset 상태가 부를 에셋을 상태 태그로 바꾼다(UE SetLinkedStateTreeOverrides —
    // Docs/Design/ StateTree 10.11절). 표 전체를 overrides의 사본으로 바꾸고, 목록에서 처음 맞는
    // 항목을 쓴다. 매개변수에 binding이 있는 상태는 바꿀 수 없다. 바꿀 에셋의 template도
    // AddLinkedTemplate로 넣는다. 실행 중에 바꾸면 다음에 새로 들어가는 상태부터 쓴다. 실행 문맥에
    // 태그 사전이 있어야 한다. Initialize와 Reset이 비우고 Stop은 그대로 둔다. 바꿀 수 없는
    // 매개변수 id는 Warning이고 기본값을 쓴다. 오류(표는 그대로): Initialize 전 NotReady, host가
    // 있는 data InvalidArgument, 묶음의 struct 형식이 types에 없으면 NotFound, 할당 실패
    // OutOfMemory.
    //
    // 사용 예:
    //   StateTreeLinkedOverride item;
    //   item.stateTag = combatTag;
    //   item.asset = archerTree;
    //   if (auto set = data.SetLinkedOverrides(types, {&item, 1}); !set) { return set; }
    Result<void> SetLinkedOverrides(TypeRegistry& types,
                                    Span<const StateTreeLinkedOverride> overrides) noexcept;

    // 활성 상태가 속한 에셋의 template이다. tree는 StateTreeActiveFrame::tree이고, 상태 번호는 이
    // template에서 읽는다. 그 실행 tree가 없으면 nullptr이다.
    //
    // 사용 예:
    //   const uint32 tree = context.ActiveStates().TreeOf(index);
    //   StringView name = data.TemplateOf(tree)->StateName(context.ActiveStates()[index].state);
    const StateTreeTemplate* TemplateOf(uint32 tree) const noexcept;

    // 실행 상태다(StateTreeExecutionContext가 바꾼다).
    const StateTreeExecutionState& ExecutionState() const noexcept {
        return state_;
    }

    // 이 실행의 전역 매개변수다(Start가 채우고 Stop이 비운다 — Docs/Design/StateTree 8.5절).
    // 스스로 끝난 tree와 frame을 만들기 전에 실패한 Start의 값은 다음 Start·Stop까지 남는다.
    // 바꾸기는 StateTreeExecutionContext::SetGlobalParameters다.
    const PropertyBag& GlobalParameters() const noexcept {
        return globalParameters_;
    }

    // 처리를 기다리는 event다(9.5절 — Start·Stop과 전환 판정이 비운다). 보내기는
    // StateTreeExecutionContext::SendEvent다. host가 있으면 맨 위 host의 것이고, 맨 위 실행만
    // 비운다.
    const StateTreeEventQueue& Events() const noexcept {
        return Root().events_;
    }

    // 시간이 지나기를 기다리는 전환이다(넣은 순서 — 9.11절). 전환을 가진 상태가 활성에서 빠지면
    // 사라진다. Start·Stop·Tick 전까지만 유효하다.
    Span<const StateTreeDelayedTransition> DelayedTransitions() const noexcept {
        return delayedTransitions_.View();
    }

    // 자는 tree를 깨울 때 부를 쪽이다(9.13절 — nullptr이면 부르지 않는다). 이 data보다 오래 살아야
    // 한다. Initialize·Reset 뒤에도 그대로다.
    void SetTickScheduler(StateTreeTickScheduler* scheduler) noexcept {
        tickScheduler_ = scheduler;
    }

    // 실행 사건을 받을 쪽이다(Docs/Design/StateTree 14.2절 — nullptr이면 사건을 만들지 않는다). 이
    // data보다 오래 살아야 한다. 도는 중에 걸면 다음 사건 앞에 Instance Push와 지금 활성 경로를
    // 먼저 낸다. host가 있는 실행의 사건은 맨 위 host의 관찰자가 받으므로 여기 건 것은 쓰지
    // 않는다. 노드 콜백이나 관찰자 안에서 부르지 않는다. Initialize·Reset 뒤에도 그대로다.
    void SetDebugObserver(StateTreeDebugObserver* observer) noexcept;

    // 뒤 사건에 실을 World 시각이다(초). 갱신을 부르기 전에 둔다. 실행 결과에는 영향이 없다.
    void SetDebugWorldTime(double seconds) noexcept {
        debugWorldTime_ = seconds;
    }

    // 지금 실행의 번호다(StateTreeDebugEvent::instance). 돌고 있지 않거나 Release면 0이다.
    uint64 DebugId() const noexcept {
        return debugId_;
    }

    // 도는 모든 tree의 전역 자리 수다(실행 중이 아니면 0).
    usize GlobalSlotCount() const noexcept;

    // 활성 자리 수다(활성 상태들의 매개변수 + task 자리).
    usize ActiveSlotCount() const noexcept {
        return slots_.Size();
    }

    // handle 자리의 값이다(GlobalInstanceData·ActiveInstanceData·StateParameterData·
    // SubtreeParameterData — 활성 자리는 handle 상태가 활성일 때만. 다른 종류·범위 밖·무효·instance
    // 없는 자리는 nullptr). 연결 상태가 부른 Subtree의 매개변수는 그 연결 상태의 값이다. handle은
    // Template()의 것이다.
    void* GetMutable(StateTreeDataHandle handle) noexcept;

    // 부른 에셋의 자리를 읽는다. handle은 templ의 것이고, templ로 도는 활성 실행 tree(뿌리 쪽부터
    // 첫 번째)에서 찾는다. 없으면 nullptr이다.
    void* GetMutable(const StateTreeTemplate& templ, StateTreeDataHandle handle) noexcept;

    // index번 실행 runtime data다(StateTreeRuntimeNode::ExecutionRuntimeIndex — 10.8절). tree가
    // 스스로 끝나도 남아 있고 다음 Start나 Stop이 없앤다. Start 전이거나 무효 번호면 nullptr이다.
    // 노드 콜백 안에서는 StateTreeExecutionContext의 것을 쓴다.
    void* GetMutableExecutionRuntime(StateTreeIndex16 index) noexcept;

    // 부른 에셋의 것이다. 이 실행이 templ을 부른 적이 있으면 지금 돌지 않아도 있다.
    void* GetMutableExecutionRuntime(const StateTreeTemplate& templ,
                                     StateTreeIndex16 index) noexcept;

    // handle 자리 값의 형식이다(없으면 빈 TypeId).
    TypeId TypeOf(StateTreeDataHandle handle) const noexcept;

private:
    friend class StateTreeDebugPhaseScope;
    friend class StateTreeExecutionContext;
    friend class StateTreeExecutionCore;
    friend class StateTreeParallelRun;
    friend class StateTreeWeakExecutionContext;

    // 맨 위 host다(host가 없으면 자신).
    StateTreeInstanceData& Root() noexcept {
        StateTreeInstanceData* data = this;
        while (data->host_ != nullptr) {
            data = data->host_;
        }

        return *data;
    }

    const StateTreeInstanceData& Root() const noexcept {
        return const_cast<StateTreeInstanceData*>(this)->Root();
    }

    // 이 실행을 돌리는 노드의 tree와 그 위의 tree들 가운데 asset의 것이 있는지다(SRD107 — host의
    // host까지 본다).
    bool IsHostedBy(ObjectHandle asset) const noexcept;

    // id의 실행 tree다(없으면 nullptr).
    StateTreeInstanceTree* FindTree(uint32 id) noexcept;
    const StateTreeInstanceTree* FindTree(uint32 id) const noexcept;
    // tree 안의 handle 자리다(없으면 nullptr).
    const StateTreeInstanceValue* Slot(StateTreeDataHandle handle,
                                       const StateTreeInstanceTree& tree) const noexcept;
    // 첫 tree의 handle 자리다(tree가 없으면 nullptr).
    const StateTreeInstanceValue* RootSlot(StateTreeDataHandle handle) const noexcept;
    // frame번째 frame의 index번 활성 자리다(없으면 nullptr).
    const StateTreeInstanceValue* ActiveSlot(uint32 frame, uint16 index) const noexcept;

    // 첫 실행 tree와 root를 뿌리로 하는 첫 frame을 만든다(4.5절 4b). 실패하면 만든 것을 소멸하고
    // frame이 없는 채로 남는다.
    Result<void> CreateFrame(StateTreeStateHandle root) noexcept;

    // CreateFrame의 만드는 몫이다. 실패하면 만들다 만 것이 남는다.
    Result<void> BuildFrame(StateTreeStateHandle root) noexcept;

    // templ의 실행 tree를 끝에 더한다: 실행 runtime data(처음이면 기본값), 전역 자리의 기본값, 알림
    // 목록과 평가 범위 버퍼의 자리다(10.10절). 실패하면 더한 tree가 없다. 목록과 버퍼는 커진 채로
    // 둘 수 있다.
    Result<StateTreeInstanceTree*> OpenTree(SharedPtr<const StateTreeTemplate> templ) noexcept;
    // id의 실행 tree를 없앤다(전역 노드는 부른 쪽이 먼저 멈춘다). 그 tree의 delegate 콜백과 알림도
    // 없앤다. id가 없으면 아무 일도 없다.
    void RemoveTree(uint32 id) noexcept;

    // 연결 template으로 넣을 수 있는지다.
    Result<void> CanLink(const SharedPtr<const StateTreeTemplate>& templ) const noexcept;
    // 넣어 둔 asset의 template이다(없으면 nullptr — 다음 AddLinkedTemplate까지 유효하다).
    const SharedPtr<const StateTreeTemplate>* FindLinkedTemplate(ObjectHandle asset) const noexcept;
    // asset의 template이 없음을 이번 실행에서 처음 알리는지다.
    bool ReportMissingTemplate(ObjectHandle asset) noexcept;

    // tag에 맞는 첫 항목을 item에 준다(없으면 nullptr — 다음 SetLinkedOverrides까지 유효하다). 표가
    // 있는데 사전이 없으면 assetName으로 Error 뒤 거짓이다.
    bool FindLinkedOverride(const tags::Tag& tag, const tags::TagDictionary* dictionary,
                            StringView assetName, StateTreeLinkedOverrideEntry*& item) noexcept;
    // entry.parameters를 templ의 기본값과 바꾼 값으로 만든다(이미 templ로 만들었으면 그대로).
    Result<void> BuildOverrideParameters(StateTreeLinkedOverrideEntry& entry,
                                         const SharedPtr<const StateTreeTemplate>& templ) noexcept;

    // templ의 실행 runtime data다(없으면 기본값으로 만든다).
    Result<StateTreeTemplateRuntime*>
    RuntimeOf(const SharedPtr<const StateTreeTemplate>& templ) noexcept;

    // 활성 자리와 모든 실행 tree, 평가 범위 버퍼를 소멸하고 frame을 없앤다(실행 runtime data와 실행
    // 상태의 다른 칸은 둔다).
    void DestroyFrame() noexcept;

    // frame·실행 runtime data·전역 매개변수·event·지연 전환을 없애고 실행 상태를 초기값으로
    // 되돌린다(template은 둔다).
    void ResetExecution() noexcept;

    // 갱신 밖에서 생긴 다음 일을 tickScheduler_에 알린다. 갱신 중이거나 돌고 있지 않으면 아무 일도
    // 없다(구현은 StateTreeExecutionSchedule.cpp).
    void WakeFor(StateTreeTickReason reason) noexcept;

    // 갱신 밖에서 부른 약한 문맥의 Run 동안 이 실행과 그 위 host들의 단계를 External로 둔다. 갱신
    // 중인 실행은 그 단계 그대로다. host도 표시해야 콜백이 host를 멈추거나 다시 시작해 이 실행을
    // 도중에 없애지 못한다(9.13절). 구현은 StateTreeWeakExecutionContext.cpp다.
    class ExternalRunScope {
    public:
        explicit ExternalRunScope(StateTreeInstanceData& data) noexcept;
        ~ExternalRunScope() noexcept;

        ExternalRunScope(const ExternalRunScope&) = delete;
        ExternalRunScope& operator=(const ExternalRunScope&) = delete;

    private:
        StateTreeInstanceData& data_;
    };

    Allocator& allocator_;
    SharedPtr<const StateTreeTemplate> template_;
    // 이 실행을 돌리는 노드가 속한 실행과, 그 노드의 실행 tree id다(콜백 밖에서 준비했으면 0이고 첫
    // tree로 본다).
    StateTreeInstanceData* host_ = nullptr;
    uint32 hostTree_ = 0;
    // LinkedAsset 상태가 부를 template이다(에셋마다 하나 — 10.10절).
    Array<SharedPtr<const StateTreeTemplate>> linkedTemplates_;
    // 상태 태그로 연결 에셋을 바꾸는 표다(10.11절).
    Array<StateTreeLinkedOverrideEntry> linkedOverrides_;
    // 이 실행이 template이 없다고 알린 에셋이다.
    Array<ObjectHandle> missingTemplates_;
    // 약한 실행 문맥이 이 data를 찾는 연결점이다(template이 있는 동안 있다).
    SharedPtr<StateTreeInstanceAnchor> anchor_;
    StateTreeTickScheduler* tickScheduler_ = nullptr;
    // 14.2절. 관찰자를 바꿀 때마다 process 안에서 새 번호를 받는다. 실행은 알린 관찰자의 번호를
    // 적어 두고, 다르면 자신을 먼저 알린다.
    StateTreeDebugObserver* debugObserver_ = nullptr;
    uint64 debugObserverId_ = 0;
    uint64 debugAnnounced_ = 0;
    // 갱신 중인 실행의 가장 안쪽 단계 범위다.
    StateTreeDebugPhaseScope* debugPhase_ = nullptr;
    uint64 debugId_ = 0;
    double debugWorldTime_ = 0.0;
    // 시작할 때의 주인이다(14.4절).
    ObjectHandle debugOwner_;
    bool debugOwnerReported_ = false;
    // 지금(또는 마지막) 실행의 번호다. frame을 만들 때마다 바뀌고 Stop이 되돌리지 않는다. 0은 아직
    // 없음이다.
    uint32 executionId_ = 0;
    StateTreeExecutionState state_;
    // 이 실행을 지나는 ExternalRunScope 수다.
    uint32 externalRuns_ = 0;
    // 활성 경로의 frame마다의 실행 칸이다(state_.activeStates.Frames()와 같은 번호 — 첫 frame은
    // 활성 상태가 없어도 있다). CreateFrame이 자리를 모두 잡아 두므로 실행 중 늘어나지 않는다.
    Array<StateTreeExecutionFrame> frames_;
    PropertyBag globalParameters_;
    StateTreeEventQueue events_;
    Array<StateTreeDelayedTransition> delayedTransitions_;
    // 노드가 묶은 delegate 콜백이다(9.12절).
    StateTreeActiveListeners listeners_;
    // 노드의 일정 tick 요청이다(9.13절).
    StateTreeScheduledTickRequests scheduledTickRequests_;
    // OnDelegate 전환이 볼 알림이다. 앞 processingBroadcasts_개는 지금 판정이 보는 것이고 그 뒤는
    // 다음 판정이 볼 것이다. 실행 tree를 만들 때 두 몫의 자리를 잡아 둔다.
    Array<StateTreeBroadcast> broadcasts_;
    usize processingBroadcasts_ = 0;
    // 노드의 실행 runtime data다(template마다 하나 — 10.8절).
    Array<UniquePtr<StateTreeTemplateRuntime>> runtimes_;
    // 실행 tree들이다(만든 순 — 첫 항목이 Start의 것이다, 10.10절).
    Array<UniquePtr<StateTreeInstanceTree>> trees_;
    // 활성 자리다(번호 = frame의 slotsBegin + 활성 자리 번호 — 경로 순으로 이어진다, 3.8절).
    Array<StateTreeInstanceValue> slots_;
    // 무작위·utility 선택의 후보다. 고르는 동안만 차 있고, 안쪽 선택이 바깥 것 뒤에 쌓는다(10.4절).
    Array<StateTreeSelectionCandidate> selectionCandidates_;
    // condition·consideration 평가 범위 instance 버퍼다(SRD27).
    StateTreeScopeBuffer evaluationScope_;
    // 평가 범위 버퍼를 목록 하나가 쓰는 중이다(겹쳐 쓰면 Fatal — 4.3절).
    bool evaluationScopeInUse_ = false;
    // property function instance 버퍼다(10.7절).
    StateTreeScopeBuffer functionScope_;
    // 묶음 하나가 함수를 부르는 중이다(함수의 콜백 안에서 겹치면 안쪽은 따로 할당한다 — SRD79).
    bool functionScopeInUse_ = false;
    // 외부 data 수집기를 부르는 중이다(그 안에서 이 data로 Start·Stop·Tick을 부르면 Error —
    // Docs/Design/StateTree 6.6절 5).
    bool collectingExternalData_ = false;
};

} // namespace rocks
