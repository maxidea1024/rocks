#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeScheduledTickHandle.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/StateTreeInstanceData.h>
#include <Tags/Tag.h>

namespace rocks {

class StateTreeRuntimeTask;

// task 하나가 나란히 돌리는 tree다(UE RunParallel task의 TreeInstanceData와
// FStateTreeRunParallelStateTreeExecutionExtension — Docs/Design/StateTree 11.17절). task의
// instance가 가진다. 다음 tick 때를 부모의 요청에 옮겨, 부모가 자도 이 tree 때문에 깬다.
class StateTreeParallelRun final : public StateTreeTickScheduler {
public:
    // 무엇을 돌릴지다. 부르는 동안만 쓴다.
    struct Request {
        // 돌릴 에셋이다(비면 override만).
        ObjectHandle asset;
        tags::Tag overrideTag;
        // asset의 전역 매개변수 가운데 바꾼 것이다.
        const PropertyBag& parameters;
        // 로그에 쓸 task 이름이다.
        StringView nodeName;
    };

    explicit StateTreeParallelRun(Allocator& allocator) noexcept : data_(allocator) {
    }

    // request의 tree를 시작한다. parent는 task의 EnterState가 받은 문맥이다. Running이면 out이 도는
    // tree다. 돌릴 수 없으면 Error 뒤 Failed다.
    static StateTreeRunStatus Start(StateTreeExecutionContext& parent, const Request& request,
                                    SharedPtr<StateTreeParallelRun>& out) noexcept;

    // values(Request::parameters와 같은 묶음)를 도는 tree의 전역 매개변수에 같은 id로 옮긴다.
    // override로 부른 tree면 하지 않는다(SRD109). 못 옮기면 Error 뒤 거짓이다.
    bool UpdateParameters(const StateTreeExecutionContext& parent, const PropertyBag& values,
                          StringView nodeName) noexcept;
    StateTreeRunStatus Tick(StateTreeExecutionContext& parent, float deltaTime) noexcept;
    // 이 tree의 전환을 판정한다. 여기서 끝나면 task를 끝낸다.
    void TriggerTransitions(StateTreeExecutionContext& parent,
                            const StateTreeRuntimeTask& task) noexcept;
    void Stop(StateTreeExecutionContext& parent, StringView nodeName) noexcept;

    void ScheduleNextTick(StateTreeTickReason reason) noexcept override;

private:
    // request가 가리키는 template과 override 항목이다(없으면 Error 뒤 거짓).
    static bool FindTemplate(StateTreeExecutionContext& parent, const Request& request,
                             SharedPtr<const StateTreeTemplate>& templ,
                             StateTreeLinkedOverrideEntry*& item) noexcept;
    static void ReportFailure(const StateTreeExecutionContext& parent, const Request& request,
                              const StateTreeTemplate& templ, ErrorCode code) noexcept;

    // templ을 이 data에 준비하고 parent 아래에서 돌릴 수 있는지 본다(아니면 Error 뒤 거짓).
    bool Open(const StateTreeExecutionContext& parent, const Request& request,
              const SharedPtr<const StateTreeTemplate>& templ) noexcept;
    StateTreeRunStatus Begin(StateTreeExecutionContext& parent, const Request& request,
                             const PropertyBag& parameters) noexcept;

    StateTreeInstanceData data_;
    // 이 tree를 돌리는 task다.
    StateTreeWeakExecutionContext owner_;
    // override로 부른 tree인지다.
    bool overridden_ = false;
    // 부모에 넣은 일정 tick 요청이다.
    StateTreeScheduledTickHandle request_;
};

} // namespace rocks
