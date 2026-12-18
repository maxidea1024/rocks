#pragma once

#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeInstanceData;
class StateTreeRuntimeNode;
class StateTreeTemplate;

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
    // data가 Initialize된 뒤 쓴다(template이 없으면 Start·Stop·Tick이 Warning 뒤 Failed).
    explicit StateTreeExecutionContext(StateTreeInstanceData& data) noexcept : data_(data) {
    }

    StateTreeExecutionContext(const StateTreeExecutionContext&) = delete;
    StateTreeExecutionContext& operator=(const StateTreeExecutionContext&) = delete;

    // 실행을 시작한다(4.5절 — Running이면 먼저 Stop한다). 결과: Running·Succeeded·Failed·Stopped.
    // 갱신 중(노드 콜백 안)이면 Error 뒤 Failed.
    StateTreeRunStatus Start() noexcept;

    // 실행을 멈춘다(4.6절). completion이 Unset·Running이면 Stopped. 갱신 중이면 미루고 Running을
    // 돌려준다. 멈춘 뒤 실행 상태는 시작 전으로 돌아간다(RunStatus Unset).
    StateTreeRunStatus Stop(StateTreeRunStatus completion = StateTreeRunStatus::Stopped) noexcept;

    // task tick과 전환을 한 번 처리한다(4.7절). deltaTime은 초(음수는 0). Running이 아니면 그
    // 실행 상태를 그대로 돌려준다.
    StateTreeRunStatus Tick(float deltaTime) noexcept;

    // tree 실행 상태다(UE GetStateTreeRunStatus — 시작 전·Stop 뒤 Unset).
    StateTreeRunStatus RunStatus() const noexcept;

    // 마지막 task 결과다(UE GetLastTickStatus — 처음 Failed).
    StateTreeRunStatus LastTickStatus() const noexcept;

    // 활성 상태 경로다(frame이 없으면 빈 값).
    const StateTreeActiveStates& ActiveStates() const noexcept;

    const StateTreeTemplate* Template() const noexcept;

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

private:
    friend class StateTreeExecutionCore;

    void* InstanceDataOfType(const StateTreeRuntimeNode& node, TypeId type) noexcept;

    StateTreeInstanceData& data_;
    // 지금 콜백 중인 노드다(UE FNodeInstanceDataScope — 없으면 nullptr).
    const StateTreeRuntimeNode* currentNode_ = nullptr;
};

} // namespace rocks
