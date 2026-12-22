#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// StateTree 실행 노드 기반이다(UE FStateTreeNodeBase의 실행 몫 — Docs/Design/StateTree 3.6절,
// SRD3). 에셋 노드의 CreateRuntimeNode가 만들고 template이 가지며 만든 뒤 const로만 부른다.
// 리플렉션이 없는 C++ 객체다. 기반 칸(번호·id·이름·형식·handle)은 컴파일이 채운다. 직접 파생하지
// 않고 StateTreeRuntimeTask·StateTreeRuntimeCondition·StateTreeRuntimeEvaluator·
// StateTreeRuntimeConsideration·StateTreeRuntimePropertyFunction에서 파생한다.
//
// 스레드: template을 쥔 쪽이 정한다(만든 뒤 바뀌지 않는다).
class ROCKS_STATETREE_API StateTreeRuntimeNode {
public:
    StateTreeRuntimeNode(const StateTreeRuntimeNode&) = delete;
    StateTreeRuntimeNode& operator=(const StateTreeRuntimeNode&) = delete;
    virtual ~StateTreeRuntimeNode() noexcept;

    // template 노드 배열 번호다.
    uint16 NodeIndex() const noexcept {
        return nodeIndex_;
    }

    // 에셋 노드 id다(UE ID).
    const Guid& NodeId() const noexcept {
        return nodeId_;
    }

    // 노드 이름이다(에셋 name, 비면 클래스 도구 이름 — template 글자를 가리킨다).
    StringView NodeName() const noexcept {
        return nodeName_;
    }

    // 에셋 노드 클래스 형식이다.
    TypeId NodeType() const noexcept {
        return nodeType_;
    }

    StateTreeNodeKind Kind() const noexcept {
        return kind_;
    }

    // instance data 자리다(UE InstanceDataHandle — instance data가 없으면 무효).
    StateTreeDataHandle InstanceDataHandle() const noexcept {
        return instanceDataHandle_;
    }

    // template 기본값 표 번호다(UE InstanceTemplateIndex — 없으면 무효).
    StateTreeIndex16 InstanceTemplateIndex() const noexcept {
        return instanceTemplateIndex_;
    }

    // 실행 runtime data 번호다(template ExecutionRuntimeTemplates() — 없으면 무효, 10.8절).
    StateTreeIndex16 ExecutionRuntimeIndex() const noexcept {
        return executionRuntimeIndex_;
    }

    // property binding 입력·출력 복사 묶음 번호다(template CopyBatches() — 없으면 무효,
    // Docs/Design/StateTree 7.7절).
    StateTreeIndex16 BindingsBatch() const noexcept {
        return bindingsBatch_;
    }

    StateTreeIndex16 OutputBindingsBatch() const noexcept {
        return outputBindingsBatch_;
    }

    // 평가 범위 버퍼(함수는 함수 범위 버퍼) 안 instance 자리 byte offset이다(Docs/Design/StateTree
    // 4.13·10.7절 —
    // InstanceDataHandle이 EvaluationScopeInstanceData일 때만 뜻이 있다).
    uint32 EvaluationScopeOffset() const noexcept {
        return evaluationScopeOffset_;
    }

private:
    friend class StateTreeCompiler;
    friend class StateTreeBindingCompiler;
    // 종류 기반 다섯만 기반 생성자를 부른다 — Kind()와 실제 형식이 늘 맞아 컴파일러가 종류를 본
    // 뒤 그 기반으로 바꿀 수 있다.
    friend class StateTreeRuntimeTask;
    friend class StateTreeRuntimeCondition;
    friend class StateTreeRuntimeEvaluator;
    friend class StateTreeRuntimeConsideration;
    friend class StateTreeRuntimePropertyFunction;

    explicit StateTreeRuntimeNode(StateTreeNodeKind kind) noexcept : kind_(kind) {
    }

    Guid nodeId_;
    TypeId nodeType_;
    StringView nodeName_;
    StateTreeDataHandle instanceDataHandle_;
    StateTreeIndex16 instanceTemplateIndex_;
    StateTreeIndex16 executionRuntimeIndex_;
    StateTreeIndex16 bindingsBatch_;
    StateTreeIndex16 outputBindingsBatch_;
    uint32 evaluationScopeOffset_ = 0;
    uint16 nodeIndex_ = 0;
    StateTreeNodeKind kind_;
};

} // namespace rocks
