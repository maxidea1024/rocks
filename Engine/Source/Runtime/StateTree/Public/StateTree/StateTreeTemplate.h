#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <Object/TypeLease.h>
#include <Object/ValueLocation.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>
#include <StateTree/StateTreeCompactFrame.h>
#include <StateTree/StateTreeCompactState.h>
#include <StateTree/StateTreeCompactTransition.h>
#include <StateTree/StateTreeCompletionDispatcher.h>
#include <StateTree/StateTreeCopyBatch.h>
#include <StateTree/StateTreeDataDesc.h>
#include <StateTree/StateTreeInstanceValue.h>
#include <StateTree/StateTreeObjectService.h>
#include <StateTree/StateTreeObjectHop.h>
#include <StateTree/StateTreePropertyCopy.h>
#include <StateTree/StateTreePropertyReference.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// StateTree 에셋 하나의 불변 실행 사본이다(UE UStateTree의 컴파일 결과 — Docs/Design/StateTree
// 3.8절). BuildStateTreeTemplate가 만들고 SharedPtr<const StateTreeTemplate>으로 나눈다. 에셋
// 객체를 쥐지 않는다(Asset은 같은 에셋 판정용 handle이다).
//
// 사용 예:
//   auto built = BuildStateTreeTemplate(assets, access, tree, allocator);
//   if (!built) { return Result<void>::Failure(built.Error()); }
//   const StateTreeTemplate& templ = *built.Value();
//   const StateTreeCompactState& root = templ.States()[StateTreeStateHandle::Root().index];
//
// 스레드: 만든 뒤 바뀌지 않으므로 여러 스레드가 함께 읽는다.
class ROCKS_STATETREE_API StateTreeTemplate {
public:
    // id → 번호 테이블 원소다(id 순).
    struct IdEntry {
        Guid id;
        uint16 index = 0;
    };

    explicit StateTreeTemplate(Allocator& allocator) noexcept;
    ~StateTreeTemplate() noexcept;
    StateTreeTemplate(const StateTreeTemplate&) = delete;
    StateTreeTemplate& operator=(const StateTreeTemplate&) = delete;

    // 상태 배열이다(번호 = StateTreeStateHandle::index).
    Span<const StateTreeCompactState> States() const noexcept {
        return states_.View();
    }

    Span<const StateTreeCompactTransition> Transitions() const noexcept {
        return transitions_.View();
    }

    Span<const StateTreeCompactFrame> Frames() const noexcept {
        return frames_.View();
    }

    // LinkedAsset 상태들과, 그 뒤에 노드들(StateTreeLinker::LinkTree)이 부르는 에셋이다(겹치지
    // 않게, 상태 번호와 만든 순서로 — 10.10·11.17절). 실행 전에 이 에셋들과 그것들이 다시 부르는
    // 에셋의 template을 StateTreeInstanceData::AddLinkedTemplate로 넣는다.
    Span<const ObjectHandle> LinkedAssets() const noexcept {
        return linkedAssets_.View();
    }

    // 실행 하나가 동시에 둘 수 있는 frame 수의 상한이다(연결 상태가 없으면 1 — 10.9절. LinkedAsset
    // 상태가 있으면 StateTreeMaxActiveFrames — 10.10절).
    uint32 MaxActiveFrames() const noexcept {
        return maxActiveFrames_;
    }

    // 실행 노드 수와 번호 index의 노드다(번호 순: evaluator → 전역 task → 상태 task → 상태마다
    // enter condition·전환 condition → 상태마다 consideration). index가 범위 밖이면 Fatal이다.
    usize NodeCount() const noexcept {
        return nodes_.Size();
    }

    const StateTreeRuntimeNode& Node(usize index) const noexcept;

    uint16 EvaluatorsBegin() const noexcept {
        return evaluatorsBegin_;
    }

    uint16 EvaluatorsNum() const noexcept {
        return evaluatorsNum_;
    }

    uint16 GlobalTasksBegin() const noexcept {
        return globalTasksBegin_;
    }

    uint16 GlobalTasksNum() const noexcept {
        return globalTasksNum_;
    }

    // 전역 task 완료 mask(bit 0부터)와 완료 방식이다.
    uint32 CompletionGlobalTasksMask() const noexcept {
        return completionGlobalTasksMask_;
    }

    StateTreeTaskCompletionType CompletionGlobalTasksControl() const noexcept {
        return completionGlobalTasksControl_;
    }

    // instance 기본값 표다(노드 InstanceTemplateIndex·상태 parameterTemplateIndex 번호). 앞
    // GlobalInstanceDataNum개가 전역 자리 기본값이다.
    Span<const StateTreeInstanceValue> InstanceTemplates() const noexcept {
        return instanceTemplates_.View();
    }

    // 노드의 실행 runtime data 기본값이다(노드 번호 순, 가진 노드만 — 10.8절).
    Span<const StateTreeInstanceValue> ExecutionRuntimeTemplates() const noexcept {
        return executionRuntimeTemplates_.View();
    }

    uint16 GlobalInstanceDataNum() const noexcept {
        return globalInstanceDataNum_;
    }

    // 전역 매개변수의 기본값이다(에셋 parameters의 사본 — Docs/Design/StateTree 8.3절). 없으면 빈
    // 묶음이다.
    const PropertyBag& DefaultParameters() const noexcept {
        return defaultParameters_;
    }

    // 상태 이름이다(에셋 name, 비면 객체 이름 — 로그용). state가 상태 번호가 아니면 Fatal이다.
    StringView StateName(StateTreeStateHandle state) const noexcept;

    // 전역 task 실행 마커다(UE bHasGlobalTickTasks·bHasGlobalTickTasksOnlyOnEvents·
    // bHasGlobalTransitionTasks·bCachedRequestGlobalTick·bCachedRequestGlobalTickOnlyOnEvents —
    // 4.13절).
    bool HasGlobalTickTasks() const noexcept {
        return hasGlobalTickTasks_;
    }

    bool HasGlobalTickTasksOnlyOnEvents() const noexcept {
        return hasGlobalTickTasksOnlyOnEvents_;
    }

    bool HasGlobalTransitionTasks() const noexcept {
        return hasGlobalTransitionTasks_;
    }

    bool CachedRequestGlobalTick() const noexcept {
        return cachedRequestGlobalTick_;
    }

    bool CachedRequestGlobalTickOnlyOnEvents() const noexcept {
        return cachedRequestGlobalTickOnlyOnEvents_;
    }

    // 모든 condition·consideration 목록의 평가 범위 요구 최대(byte 크기·정렬 — Start가 버퍼를
    // 이만큼 만든다).
    uint32 MaxEvaluationScopeSize() const noexcept {
        return maxEvaluationScopeSize_;
    }

    uint32 MaxEvaluationScopeAlignment() const noexcept {
        return maxEvaluationScopeAlignment_;
    }

    // 모든 복사 묶음의 함수 범위 요구 최대다(10.7절 — Start가 버퍼를 이만큼 만든다).
    uint32 MaxFunctionScopeSize() const noexcept {
        return maxFunctionScopeSize_;
    }

    uint32 MaxFunctionScopeAlignment() const noexcept {
        return maxFunctionScopeAlignment_;
    }

    // id로 찾는다(없으면 무효). 컴파일이 id가 비지 않고 겹치지 않음을 보장한다.
    StateTreeStateHandle FindState(const Guid& id) const noexcept;
    StateTreeIndex16 FindNode(const Guid& id) const noexcept;
    StateTreeIndex16 FindTransition(const Guid& id) const noexcept;

    // 위의 반대다(실행 기록과 중단점용 — 차례로 찾는다). 번호가 범위 밖이면 빈 id다. 노드는
    // Node(index).NodeId()다.
    Guid StateId(StateTreeStateHandle state) const noexcept;
    Guid TransitionId(StateTreeIndex16 transition) const noexcept;

    // 이 template의 번호다. 만들 때 process 안에서 새로 준다(1부터). 같은 에셋을 다시 컴파일하면
    // 다르다. 주소와 달리 다시 쓰이지 않으므로 실행 기록이 template을 가리킬 때 쓴다(14.5절).
    uint32 Number() const noexcept {
        return number_;
    }

    // 에셋 이름(로그)과 에셋 handle(같은 에셋 판정)이다.
    StringView AssetName() const noexcept {
        return assetName_.View();
    }

    ObjectHandle Asset() const noexcept {
        return asset_;
    }

    // 컴파일한 스키마 클래스다(Docs/Design/StateTree 6.2절 — 부모 문맥 생성자가 같은 스키마인지
    // 본다).
    TypeId SchemaType() const noexcept {
        return schemaType_;
    }

    // 문맥 data 서술이다(번호 순 — 6.3절).
    Span<const StateTreeDataDesc> ContextDataDescs() const noexcept {
        return contextDataDescs_.View();
    }

    // 외부 data 서술이다(linker 연결 순 — 6.4절).
    Span<const StateTreeDataDesc> ExternalDataDescs() const noexcept {
        return externalDataDescs_.View();
    }

    // 이름으로 문맥 data 번호를 찾는다(없으면 무효).
    StateTreeIndex16 FindContextData(StringView name) const noexcept;

    // property binding 복사 표·묶음·공용 값 자리 단계 pool이다(Docs/Design/StateTree 7.7절).
    // 실행 노드 BindingsBatch()·OutputBindingsBatch()가 묶음 번호를 가리킨다.
    Span<const StateTreePropertyCopy> Copies() const noexcept {
        return copies_.View();
    }

    Span<const StateTreeCopyBatch> CopyBatches() const noexcept {
        return copyBatches_.View();
    }

    Span<const ValueLocationStep> CopySteps() const noexcept {
        return copySteps_.View();
    }

    // 복사의 소스가 거치는 객체 단계 pool이다(12.10절).
    Span<const StateTreeObjectHop> ObjectHops() const noexcept {
        return objectHops_.View();
    }

    // property ref가 가리키는 소스 자리 표다(StateTreePropertyRef::index의 번호 순 — 8.7절).
    Span<const StateTreePropertyReference> PropertyReferences() const noexcept {
        return propertyReferences_.View();
    }

    // task가 끝날 때 알릴 dispatcher 표다(9.12절).
    Span<const StateTreeCompletionDispatcher> CompletionDispatchers() const noexcept {
        return completionDispatchers_.View();
    }

    // 켜진 OnDelegate 전환 수다(전환이 볼 알림 목록의 상한).
    uint32 DelegateTransitionCount() const noexcept {
        return delegateTransitionCount_;
    }

    // binding과 event 서술이 쓰는 형식 lease다(소스·대상 root와 InstancedStruct 단계의 담긴 형식,
    // event payload 형식 — 단계의 thunk와 값 연산 표가 가리키는 등록을 template이 사는 동안
    // 붙잡는다, 7.2절 수명).
    Span<const TypeLease> BindingTypes() const noexcept {
        return bindingTypes_.View();
    }

    // 실행에 태그 사전이 필요한지다(태그가 있는 event 서술이나 태그 condition이 하나라도 있다 —
    // SRD6, 9.3·11.10절). 사전 없이 Start·Tick을 부르면 Error 뒤 Failed다.
    bool NeedsTagDictionary() const noexcept {
        return needsTagDictionary_;
    }

    // 실행에 객체 접근이 필요한지다(객체 condition이나 객체의 멤버를 읽는 binding이 하나라도 있다 —
    // 11.11·12.10절). 없이 Start·Tick을 부르면 Error 뒤 Failed다.
    bool NeedsObjectAccess() const noexcept {
        return needsObjectAccess_;
    }

    // 그 객체 접근이 주어야 하는 서비스다(겹치지 않음 — 12.2절). 하나라도 없으면 위와 같다.
    Span<const StateTreeObjectService> ObjectServices() const noexcept {
        return objectServices_.View();
    }

    // 할 일이 없으면 재울 수 있는지다(컴파일 때 스키마의 값 — 9.13절).
    bool IsScheduledTickAllowed() const noexcept {
        return scheduledTickAllowed_;
    }

    // 상태를 고르는 규칙이다(컴파일 때 스키마의 값 — 10.12절).
    StateTreeStateSelectionRules StateSelectionRules() const noexcept {
        return stateSelectionRules_;
    }

private:
    friend class StateTreeCompiler;
    friend class StateTreeBindingCompiler;

    // text_ 안 글자 범위다.
    struct TextRange {
        uint32 begin = 0;
        uint32 size = 0;
    };

    Array<StateTreeCompactState> states_;
    Array<StateTreeCompactTransition> transitions_;
    Array<StateTreeCompactFrame> frames_;
    Array<ObjectHandle> linkedAssets_;
    Array<UniquePtr<StateTreeRuntimeNode>> nodes_;
    Array<StateTreeInstanceValue> instanceTemplates_;
    Array<StateTreeInstanceValue> executionRuntimeTemplates_;
    PropertyBag defaultParameters_;
    Array<IdEntry> stateIds_;
    Array<IdEntry> nodeIds_;
    Array<IdEntry> transitionIds_;
    Array<StateTreeDataDesc> contextDataDescs_;
    Array<StateTreeDataDesc> externalDataDescs_;
    Array<StateTreePropertyCopy> copies_;
    Array<StateTreeCopyBatch> copyBatches_;
    Array<ValueLocationStep> copySteps_;
    Array<StateTreeObjectHop> objectHops_;
    Array<StateTreePropertyReference> propertyReferences_;
    Array<StateTreeCompletionDispatcher> completionDispatchers_;
    Array<TypeLease> bindingTypes_;
    Array<StateTreeObjectService> objectServices_;
    // 상태 이름 범위다(states_와 같은 번호).
    Array<TextRange> stateNames_;
    // 노드 이름 글자다(노드 NodeName이 가리킨다).
    String text_;
    String assetName_;
    ObjectHandle asset_;
    TypeId schemaType_;
    uint32 number_;
    uint32 completionGlobalTasksMask_ = 0;
    uint32 delegateTransitionCount_ = 0;
    uint32 maxActiveFrames_ = 1;
    uint32 maxEvaluationScopeSize_ = 0;
    uint32 maxEvaluationScopeAlignment_ = 1;
    uint32 maxFunctionScopeSize_ = 0;
    uint32 maxFunctionScopeAlignment_ = 1;
    uint16 evaluatorsBegin_ = 0;
    uint16 evaluatorsNum_ = 0;
    uint16 globalTasksBegin_ = 0;
    uint16 globalTasksNum_ = 0;
    uint16 globalInstanceDataNum_ = 0;
    StateTreeTaskCompletionType completionGlobalTasksControl_ = StateTreeTaskCompletionType::Any;
    StateTreeStateSelectionRules stateSelectionRules_ = StateTreeStateSelectionRules::Default;
    bool needsTagDictionary_ = false;
    bool needsObjectAccess_ = false;
    bool scheduledTickAllowed_ = false;
    bool hasGlobalTickTasks_ = false;
    bool hasGlobalTransitionTasks_ = false;
    bool cachedRequestGlobalTick_ = false;
    bool hasGlobalTickTasksOnlyOnEvents_ = false;
    bool cachedRequestGlobalTickOnlyOnEvents_ = false;
};

} // namespace rocks
