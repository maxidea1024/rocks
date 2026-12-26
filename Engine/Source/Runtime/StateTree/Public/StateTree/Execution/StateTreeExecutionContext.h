#pragma once

#include <Core/Math/RandomStream.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <StateTree/Execution/StateTreeActiveListener.h>
#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeDataView.h>
#include <StateTree/Execution/StateTreeLoopEvents.h>
#include <StateTree/Execution/StateTreeScheduledTick.h>
#include <StateTree/Execution/StateTreeScheduledTickHandle.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <StateTree/Execution/StateTreeTransitionRequest.h>
#include <StateTree/StateTreeExternalDataHandle.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

class StateTreeExecutionCore;
class StateTreeExternalDataCollector;
class StateTreeInstanceData;
class StateTreeObjectAccess;
class StateTreeRuntimeNode;
class StateTreeRuntimeTask;
class StateTreeTemplate;
class StateTreeWeakExecutionContext;
struct StateTreeDataDesc;
struct StateTreeDelegateDispatcher;
struct StateTreePropertyRef;

// StateTree 실행 문맥이다(UE FStateTreeExecutionContext — Docs/Design/StateTree 4.2절). 실행
// 상태를 가진 StateTreeInstanceData를 빌려 그 template으로 실행한다. 문맥 자신은 호출 중인
// 노드 마커 말고는 상태가 없어 쓰는 쪽이 호출마다 만든다. 노드 콜백은 받은 문맥으로 자기
// instance를 읽고 Stop을 부른다(콜백 안의 Stop은 갱신 끝으로 미뤄진다 — 4.6절).
//
// 사용 예:
//   StateTreeInstanceData data(allocator);
//   if (auto made = data.Initialize(templ); !made) { return made; }
//   StateTreeExecutionContext context(data);
//   context.Start();
//   while (context.Tick(deltaTime) == StateTreeRunStatus::Running) { ... }
//
// 노드 콜백 예:
//   StateTreeRunStatus MyTask::Tick(StateTreeExecutionContext& context, float dt) const noexcept {
//       auto* instance = context.InstanceDataAs<MyTaskInstance>(*this);
//       instance->elapsed += dt;
//       return instance->elapsed >= duration_ ? StateTreeRunStatus::Succeeded
//                                             : StateTreeRunStatus::Running;
//   }
//
// 스레드: data를 가진 쪽 스레드 전용이다.
class ROCKS_STATETREE_API StateTreeExecutionContext {
public:
    // data가 Initialize된 뒤 쓴다(template이 없으면 Start·Stop·Tick이 Warning 뒤 Failed). tags는
    // 태그 계층 판정에 쓰는 사전이다(SRD6·SRD36 — 컴포넌트는 World::Tags()를 넘긴다). 사전이
    // 필요한 판정(Includes 시작 태그 등)을 사전 없이 부르면 그 호출이 Error 뒤 실패한다. 사전은
    // 문맥보다 오래 살아야 한다.
    explicit StateTreeExecutionContext(StateTreeInstanceData& data,
                                       const tags::TagDictionary* tags = nullptr) noexcept
        : data_(data), tags_(tags) {
    }

    // 부모 문맥에서 만드는 문맥이다(UE 복사 생성자 — Docs/Design/StateTree 6.5절, SRD46). 노드
    // 콜백 안에서 다른 instance data를 돌릴 때(RunParallel 등) 쓴다. 태그 사전·객체 접근·수집기를
    // 넘기고, 두 template의 스키마가 같으면 문맥 data view를 복사한다. 다르면 Error 뒤 문맥 data는
    // 빈 채다. 외부 data 수집 결과는 넘기지 않는다(이 문맥이 자기 template으로 수집한다).
    StateTreeExecutionContext(const StateTreeExecutionContext& parent,
                              StateTreeInstanceData& data) noexcept;

    StateTreeExecutionContext(const StateTreeExecutionContext&) = delete;
    StateTreeExecutionContext& operator=(const StateTreeExecutionContext&) = delete;

    // 실행을 Root에서 시작한다(4.5절 — Running이면 먼저 Stop한다). 결과: Running·Succeeded·
    // Failed·Stopped. 갱신 중(노드 콜백 안)이면 Error 뒤 Failed.
    StateTreeRunStatus Start() noexcept;

    // 인자로 시작한다(5.2절). startState가 있으면 그 태그로 찾은 상태에서 시작하고 frame 뿌리는
    // 그 상태의 맨 위 조상이다. 찾지 못하면 Warning, Includes인데 사전이 없으면 Error 뒤 Failed다.
    // 실패해도 실행 상태는 시작 전(RunStatus Unset)으로 남는다.
    StateTreeRunStatus Start(const StateTreeStartParameters& parameters) noexcept;

    // 실행을 멈춘다(4.6절). completion이 Unset·Running이면 Stopped. 갱신 중이면 미루고 Running을
    // 돌려준다. 멈춘 뒤 실행 상태는 시작 전으로 돌아간다(RunStatus Unset).
    StateTreeRunStatus Stop(StateTreeRunStatus completion = StateTreeRunStatus::Stopped) noexcept;

    // 실행 중 전역 매개변수를 parameters의 사본으로 통째로 바꾼다(UE SetGlobalParameters —
    // Docs/Design/StateTree 8.5절). 새 값은 다음 binding 복사부터 보인다. 노드 콜백 안에서도 부를
    // 수 있다. 읽기는 InstanceData().GlobalParameters()다. 오류(값은 그대로): 시작 전·멈춘 뒤
    // NotReady, 배치가 template의 DefaultParameters와 다름 TypeMismatch, 사본 할당 실패는 그 오류.
    Result<void> SetGlobalParameters(const PropertyBag& parameters) noexcept;

    // task tick과 전환을 한 번 처리한다(4.7절). deltaTime은 초(음수는 0). Running이 아니면 그
    // 실행 상태를 그대로 돌려준다.
    StateTreeRunStatus Tick(float deltaTime) noexcept;

    // Tick의 앞 절반이다(5.3절 — task tick과 완료만, 전환은 TickTriggerTransitions가 한다). 끝에서
    // 미룬 Stop을 처리한다. 다른 tree 안에서 이 tree를 나눠 돌릴 때 쓴다(UE RunParallel task).
    StateTreeRunStatus TickUpdateTasks(float deltaTime) noexcept;

    // Tick의 뒤 절반이다(5.3절 — 전환 판정과 적용). 앞 갱신의 결과로 판정한다.
    StateTreeRunStatus TickTriggerTransitions() noexcept;

    // 상태 전환을 요청한다(5.4절). 전환 판정 중(task TriggerTransitions 콜백 안)이면 바로 판정에
    // 넣고 — 선택이 실패하면 요청은 없다 — 그 밖이면 대기열에 넣어 다음 판정 처음에 처리한다.
    // 대기열 요청의 소스는 지금 콜백 중인 상태(없으면 뿌리)이고, 소비 전에 그 상태가 빠지면
    // 무시된다.
    // 오류(로그 뒤 무시): frame 없음·활성 상태 없음 Warning, 대기열 32개 넘침 Error,
    // condition·consideration·함수 콜백 안 바로 처리 Error(SRD37).
    void RequestTransition(const StateTreeTransitionRequest& request) noexcept;

    void RequestTransition(
        StateTreeStateHandle target,
        StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal,
        StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None) noexcept;

    // task를 끝낸다(5.5절). task 콜백(EnterState·ExitState·StateCompleted·Tick·TriggerTransitions)
    // 안에서 그 task로만 부른다 — 아니면 Error 뒤 무시한다(SRD39). 완료 칸은 높은 결과만
    // 덮어쓰므로 콜백이 뒤이어 Running을 돌려줘도 끝낸 결과가 남는다. Tick 안이면 같은 Tick에,
    // 그 밖이면 다음 판정에서 상태가 끝난 것으로 처리된다.
    void FinishTask(const StateTreeRuntimeTask& task, StateTreeFinishTaskType type) noexcept;

    // ---- event(9.5절). 노드 콜백 안에서도 밖에서도 부른다.

    // event를 보낸다(UE SendEvent). 다음 전환 판정까지 대기열에 남아 OnEvent 전환과 상태의 필요
    // event가 쓰고, 판정이 끝나면 쓰이지 않은 것도 사라진다. Start와 Stop도 대기열을 비우므로 시작
    // 전에 보낸 event는 남지 않는다. payload의 allocator와 형식 등록은 이 instance data(host가
    // 있으면 맨 위 실행의 것)보다 오래 살아야 한다. 거짓(event는 버린다): 태그도 payload도 없음,
    // 이미 64개가 있음, 할당 실패(셋 다 Error), template 없음(Warning). 다른 실행을 host로 둔
    // 실행은 맨 위 실행의 대기열에 보낸다 (11.16절).
    //
    // 사용 예:
    //   InstancedStruct<> payload;
    //   if (auto made = payload.Emplace<DamageInfo>(types, allocator); !made) { return made; }
    //   payload.Get<DamageInfo>()->amount = 10;
    //   static_cast<void>(context.SendEvent(damagedTag, Move(payload)));
    bool SendEvent(tags::Tag tag, InstancedStruct<> payload = {}, Name origin = {}) noexcept;

    // 지금 있는 event를 보낸 순서로 돈다(UE ForEachEvent). visit는 const StateTreeSharedEvent&를
    // 받아 StateTreeLoopEvents를 돌려준다. visit 안에서 event를 보내거나 빼도 된다 — 새로 보낸
    // 것은 이번 순회에 들지 않는다.
    template <class Visit>
    void ForEachEvent(Visit&& visit) noexcept {
        uint64 sequence = 0;
        const uint64 last = LastEventSequence();
        for (StateTreeSharedEvent event = NextEvent(sequence, last); event.Get() != nullptr;
             event = NextEvent(sequence, last)) {
            const StateTreeLoopEvents next = visit(event);
            if (next == StateTreeLoopEvents::Break) {
                return;
            }

            if (next == StateTreeLoopEvents::Consume) {
                static_cast<void>(ConsumeEvent(event));
            }
        }
    }

    // event를 대기열에서 뺀다(UE ConsumeEvent). 대기열에 없으면 거짓이다. 이미 그 event를 받은
    // 상태는 계속 읽을 수 있다.
    bool ConsumeEvent(const StateTreeSharedEvent& event) noexcept;

    // ---- delegate(9.12절)

    // 지금 콜백 중인 노드로 listener의 콜백을 묶는다(UE BindDelegate). 같은 listener를 다시 묶으면
    // 앞의 콜백을 바꾼다. 노드가 속한 상태를 나가면 저절로 풀리고, 전역 노드의 것은 실행이 끝날 때
    // 풀린다. 이어지지 않은 listener는 아무 일 없이 성공한다. 오류(앞의 콜백은 그대로다): 노드 콜백
    // 밖 NotReady, 할당 실패 OutOfMemory. 예는 StateTreeDelegateListener.h에 있다.
    Result<void> BindDelegate(const StateTreeDelegateListener& listener,
                              StateTreeDelegateCallback callback) noexcept;

    // 묶은 콜백을 푼다(UE UnbindDelegate — 없으면 아무 일도 없다). 그 콜백 안에서 불러도 된다.
    void UnbindDelegate(const StateTreeDelegateListener& listener) noexcept;

    // dispatcher를 듣는 콜백을 묶은 순서로 바로 부르고, 활성 상태의 OnDelegate 전환이 다음 판정에서
    // 보게 한다(UE BroadcastDelegate). 노드 콜백 안에서만 부른다 — 밖이면 Error 뒤 무시한다. 상태를
    // 나간 노드의 콜백과, 부르는 동안 새로 묶은 콜백은 부르지 않는다. 콜백은 이 문맥을 받으므로
    // 갱신 밖에서 알리면 외부 data를 읽을 수 없다(StateTreeDelegateCallback).
    void BroadcastDelegate(const StateTreeDelegateDispatcher& dispatcher) noexcept;

    // ---- 콜백 밖에서 이어 쓰기(9.13절)

    // 지금 콜백 중인 노드·상태를 기억하는 약한 실행 문맥이다(UE MakeWeakExecutionContext). 비동기
    // 일이 끝났을 때 그 노드가 아직 돌고 있으면 그것으로 이어 간다. 콜백 밖에서 만들면 instance
    // data만 가리킨다. 예는 StateTreeWeakExecutionContext.h에 있다.
    StateTreeWeakExecutionContext MakeWeakExecutionContext() const noexcept;

    // 지금 콜백 중인 노드다(밖이면 nullptr).
    const StateTreeRuntimeNode* CurrentNode() const noexcept {
        return currentNode_;
    }

    // 지금 콜백 중인 노드의 입력·출력 binding을 다시 복사한다(UE 같은 이름). 콜백이 기다리는 동안
    // 바뀐 입력을 읽거나, 비동기로 채운 출력을 바로 내보낼 때 쓴다. 모든 복사를 했거나 binding이
    // 없으면 참이다. 거짓: 소스 자리가 지금 없어 일부를 건너뜀, 할당 실패(Error 뒤 tree를 멈춘다),
    // 노드 콜백 밖(Error).
    bool CopyInputBindings() noexcept;
    bool CopyOutputBindings() noexcept;

    // ---- 일정 tick(9.13절). 스키마의 IsScheduledTickAllowed가 참인 tree만 재운다.

    // 다음에 언제 Tick을 불러야 하는지다(UE GetNextScheduledTick). 가진 쪽이 Start·Tick 뒤에
    // 묻는다. 그 뒤 갱신 밖에서 일이 생기면 StateTreeTickScheduler가 알린다. 자다 깬 Tick에는
    // 실제로 지난 시간을 넘긴다.
    StateTreeScheduledTick NextScheduledTick() const noexcept;

    // 이 실행이 tick 때에 넣을 요청을 더한다(UE AddScheduledTickRequest). 여러 요청은 EveryFrame,
    // NextFrame, 가장 짧은 시간 순으로 하나를 고른다. 상태를 나가도 남으므로 노드는 ExitState에서
    // 지운다. Start·Stop은 모두 지운다. 오류: 실행 중이 아님 NotReady, 할당 실패 OutOfMemory.
    //
    // 사용 예(0.5초마다 도는 task):
    //   auto added = context.AddScheduledTickRequest(StateTreeScheduledTick::After(0.5f));
    Result<StateTreeScheduledTickHandle>
    AddScheduledTickRequest(StateTreeScheduledTick tick) noexcept;

    // 요청을 바꾸거나 지운다. handle의 요청이 없으면 거짓이다.
    bool UpdateScheduledTickRequest(StateTreeScheduledTickHandle handle,
                                    StateTreeScheduledTick tick) noexcept;
    bool RemoveScheduledTickRequest(StateTreeScheduledTickHandle handle) noexcept;

    // 이 실행의 난수다(Docs/Design/StateTree 9.11절). 노드가 뽑으면 같은 seed와 같은 입력에서 같은
    // 결과가 나온다. 전환 지연과 무작위 선택도 같은 순서에서 뽑으므로, 뽑는 횟수가 바뀌면 그 뒤의
    // 결과도 바뀐다. seed는 StateTreeStartParameters::randomSeed이고, 비우면 모든 instance가 같은
    // 순서로 뽑는다.
    //
    // 사용 예(task 노드):
    //   const float wait = context.Random().NextFloatInRange(1.0f, 3.0f);
    RandomStream& Random() noexcept;

    // 받은 태그 사전이다(없으면 nullptr). StateTreeBuildContext::RequireTagDictionary를 부른
    // 노드에는 늘 있다.
    //
    // 사용 예(condition 노드):
    //   const tags::TagDictionary& tags = *context.Tags();
    //   return tags.Matches(tags::Resolve(tags, instance.tag), fire_);
    const tags::TagDictionary* Tags() const noexcept {
        return tags_;
    }

    // 객체를 확인하는 길을 준다(Docs/Design/StateTree 11.11절). 객체 condition이 있는 tree는
    // 시작하기 전에 주어야 한다. objects는 이 문맥과 여기서 만든 약한 문맥보다 오래 살아야 한다.
    // 갱신 중(노드 콜백 안)이면 Error 뒤 무시한다.
    void SetObjectAccess(const StateTreeObjectAccess* objects) noexcept;

    // 받은 객체 접근이다(없으면 nullptr). StateTreeBuildContext::RequireObjectAccess를 부른
    // 노드에는 늘 있다.
    const StateTreeObjectAccess* ObjectAccess() const noexcept {
        return objects_;
    }

    // tree 실행 상태다(UE GetStateTreeRunStatus — 시작 전·Stop 뒤 Unset).
    StateTreeRunStatus RunStatus() const noexcept;

    // 마지막 task 결과다(UE GetLastTickStatus — 처음 Failed).
    StateTreeRunStatus LastTickStatus() const noexcept;

    // 활성 상태 경로다(frame이 없으면 빈 값).
    const StateTreeActiveStates& ActiveStates() const noexcept;

    const StateTreeTemplate* Template() const noexcept;

    // 지금 콜백 중인 노드가 든 template이다(콜백 밖이면 Template()). LinkedAsset 상태가 부른 에셋의
    // 노드면 그 에셋의 것이다. 노드의 로그가 자기 에셋을 말할 때 쓴다.
    const StateTreeTemplate* CurrentTemplate() const noexcept;

    // 노드 instance의 값을 만드는 allocator다. instance 멤버에 값을 옮기는 일반 코드가 쓴다.
    Allocator& InstanceAllocator() const noexcept;

    // 이 문맥이 빌린 실행 상태다(UE GetMutableInstanceData). 노드 콜백이 같은 상태로 다른 문맥을
    // 만들 때 쓴다 — 새 문맥은 지금 노드·지금 상태 마커가 없다(5.6절).
    StateTreeInstanceData& InstanceData() const noexcept {
        return data_;
    }

    // 노드 콜백 안에서 그 노드의 instance 자리다(전역·활성·평가 범위 — handle 종류로). instance가
    // 없는 노드는 nullptr. node가 지금 콜백 중인 노드가 아니면 Fatal이다(UE GetInstanceData의
    // check). 자리는 그 콜백이 끝날 때까지 유효하다.
    void* InstanceDataOf(const StateTreeRuntimeNode& node) noexcept;

    // 위 자리를 T로 본다. 자리 형식이 T가 아니면(instance 없음 포함) Fatal이다 — 노드는 자기
    // instance 형식을 안다. T의 MetaCompiler 생성 헤더가 먼저 포함돼야 한다.
    template <class T>
    T* InstanceDataAs(const StateTreeRuntimeNode& node) noexcept {
        return static_cast<T*>(InstanceDataOfType(node, TypeIdOf<T>()));
    }

    // 노드 콜백 안에서 그 노드의 실행 runtime data다(UE GetExecutionRuntimeData — Docs/Design/
    // StateTree 10.8절). 노드가 상태에 드나들어도 남고 Stop이 없앤다. 없는 노드는 nullptr다. node가
    // 지금 콜백 중인 노드가 아니면 Fatal이다. 평가 범위 instance와 달리 delegate 콜백과 약한
    // 문맥에서도 읽힌다.
    void* ExecutionRuntimeDataOf(const StateTreeRuntimeNode& node) noexcept;

    // 위 자리를 T로 본다. 형식이 T가 아니면(없음 포함) Fatal이다.
    //
    // 사용 예:
    //   auto* runtime = context.ExecutionRuntimeDataAs<MyTaskRuntimeData>(*this);
    //   ++runtime->enterCount;
    template <class T>
    T* ExecutionRuntimeDataAs(const StateTreeRuntimeNode& node) noexcept {
        return static_cast<T*>(ExecutionRuntimeDataOfType(node, TypeIdOf<T>()));
    }

    // ---- 문맥 data(6.5절). 스키마가 정한 이름으로 설정한다. view의 lease·값은 이 문맥보다
    // 오래 살아야 한다. 필수 data가 없거나 형식이 맞지 않으면 Start·Stop·Tick이 Error 뒤
    // Failed다(6.6절).
    //
    // 출력 binding이 문맥 struct 멤버에 쓰면, 할당하는 값(Array·String·InstancedStruct 등)은
    // instance data의 allocator로 만들어지고 그 멤버는 그 뒤 그 allocator를 쓴다. 그런 문맥 값은
    // instance data에 준 allocator보다 먼저 소멸해야 한다(7.9절).

    // 이름의 문맥 data를 설정한다(빈 view로 지운다). 없는 이름이면 거짓이다.
    bool SetContextDataByName(StringView name, StateTreeDataView view) noexcept;

    // 이름의 문맥 data다(없는 이름·설정 안 함은 빈 view).
    StateTreeDataView ContextDataByName(StringView name) const noexcept;

    // 필수 문맥 data가 모두 설정·호환이고 선택은 설정됐으면 호환인지다(UE
    // AreContextDataViewsValid).
    bool AreContextDataViewsValid() const noexcept;

    // 외부 data 수집기다(UE SetCollectExternalDataCallback). 갱신 중(노드 콜백 안)이면 Error 뒤
    // 무시한다. 수집기는 이 문맥보다 오래 살아야 한다.
    void SetExternalDataCollector(StateTreeExternalDataCollector* collector) noexcept;

    // ---- 노드 콜백이 읽는 외부 data(6.5절). 무효 handle(연결하지 않은 칸)은 빈 값이다. 지금
    // 콜백 중인 노드가 없거나 이 문맥의 수집이 성공하지 않았거나 handle이 이 template의 서술과
    // 맞지 않으면 Fatal이다.

    // 이 문맥으로 외부 data를 읽어도 되는지다(수집이 성공했다). 갱신이 부른 콜백에서는 늘 참이고,
    // 약한 문맥의 Run 안과 거기서 알린 콜백에서는 거짓이다.
    //
    // 사용 예(delegate 콜백):
    //   if (context.IsExternalDataReady()) { Use(*context.ExternalDataAs<Health>(health_)); }
    bool IsExternalDataReady() const noexcept;

    // 수집한 view다(선택 data가 없으면 빈 view).
    StateTreeDataView ExternalData(const StateTreeExternalDataHandle& handle) const noexcept;

    // struct 외부 data를 T로 본다(선택 data가 없으면 nullptr). 서술이 struct가 아니거나 handle
    // 형식이 T가 아니면 Fatal이다. T의 MetaCompiler 생성 헤더가 먼저 포함돼야 한다.
    template <class T>
    T* ExternalDataAs(const StateTreeExternalDataHandle& handle) const noexcept {
        return static_cast<T*>(ExternalStructOfType(handle, TypeIdOf<T>()));
    }

    // 객체(클래스·interface 서술) 외부 data의 handle이다(선택 data가 없으면 빈 handle). 서술이
    // struct면 Fatal이다. 노드는 handle로 Registry에서 빌린다.
    ObjectHandle ExternalObject(const StateTreeExternalDataHandle& handle) const noexcept;

private:
    friend class StateTreeExecutionCore;
    friend class StateTreeInstanceData;
    friend class StateTreeWeakExecutionContext;
    friend struct StateTreePropertyRef;
    friend struct StateTreeParameterRef;

    // template 하나의 외부 data를 모은 결과다(문맥마다 한 번 — UE FCollectedExternalDataCache,
    // 6.6절 2·10.10절). 모으지 못한 것도 남겨 다시 묻지 않는다.
    struct ExternalDataSet {
        SharedPtr<const StateTreeTemplate> templ;
        // dataViews_에서 첫 외부 data 번호다.
        uint16 begin = 0;
        bool collected = false;
    };

    uint64 LastEventSequence() const noexcept;
    // 순번이 sequence보다 크고 last 이하인 첫 event다(없으면 빈 포인터).
    StateTreeSharedEvent NextEvent(uint64& sequence, uint64 last) const noexcept;
    void* InstanceDataOfType(const StateTreeRuntimeNode& node, TypeId type) noexcept;
    void* ExecutionRuntimeDataOfType(const StateTreeRuntimeNode& node, TypeId type) noexcept;
    void* ExternalStructOfType(const StateTreeExternalDataHandle& handle,
                               TypeId type) const noexcept;
    // handle의 서술과 view다(무효 handle은 nullptr — 계약 위반은 Fatal). handle은 지금 노드가 든
    // template의 것이다.
    const StateTreeDataDesc* FindExternalDesc(const StateTreeExternalDataHandle& handle,
                                              StateTreeDataView& view) const noexcept;
    // templ의 외부 data를 모은 결과다(모은 적이 없으면 nullptr).
    const ExternalDataSet* FindExternalSet(const StateTreeTemplate* templ) const noexcept;
    // 문맥 data의 view 칸을 연다(template이 바뀌었으면 외부 data까지 비우고 다시 연다).
    void OpenDataViews() noexcept;
    // 번호의 문맥 data view다(칸을 아직 열지 않았으면 빈 view).
    StateTreeDataView ContextView(usize index) const noexcept;
    // 지금 노드 콜백을 부르고 있는 실행 핵심이다(콜백 밖이면 nullptr — property ref가 쓴다).
    StateTreeExecutionCore* CallbackCore() const noexcept {
        return currentNode_ != nullptr ? core_ : nullptr;
    }

    void ReportOutsideCallback(StringView function) const noexcept;
    // 요청이 바뀐 뒤 다음 tick 때가 previous와 다르면 깨운다.
    void WakeForScheduledTick(const StateTreeScheduledTick& previous) noexcept;

    StateTreeInstanceData& data_;
    const tags::TagDictionary* tags_ = nullptr;
    const StateTreeObjectAccess* objects_ = nullptr;
    StateTreeExternalDataCollector* collector_ = nullptr;
    // 문맥 data(앞, 첫 template의 수)와 template마다 모은 외부 data(뒤, externalSets_ 순)다(UE
    // ContextAndExternalDataViews — SRD44·SRD88).
    InlineArray<StateTreeDataView, StateTreeMaxContextDataViews> dataViews_;
    // dataViews_를 연 template이다(null이면 아직 열지 않았다).
    const StateTreeTemplate* dataViewsTemplate_ = nullptr;
    InlineArray<ExternalDataSet, StateTreeMaxExternalDataSets> externalSets_;
    // 이 문맥으로 호출 중인 실행 핵심이다(Start·Stop·Tick 동안만 — 바로 처리 요청이 쓴다).
    StateTreeExecutionCore* core_ = nullptr;
    // 지금 콜백 중인 노드다(UE FNodeInstanceDataScope — 없으면 nullptr).
    const StateTreeRuntimeNode* currentNode_ = nullptr;
    // 지금 콜백 중인 노드가 속한 상태다(UE CurrentlyProcessedState — 전역 노드는 무효, 5.6절).
    StateTreeStateHandle currentState_;
    // 약한 문맥이 빌려준 문맥이다. 문맥 data가 없으므로 Stop은 늘 미룬다(9.13절).
    bool lent_ = false;
    // 지금 노드를 나중에 부른 것이다(delegate 콜백·약한 문맥). condition·consideration·함수의 평가
    // 범위 instance는 이미 없다.
    bool afterEvaluation_ = false;
};

} // namespace rocks
