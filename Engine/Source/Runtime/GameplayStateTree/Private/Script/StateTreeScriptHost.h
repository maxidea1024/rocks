#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

class StateTreeExecutionContext;
class StateTreeScriptInstance;
struct StateTreeScriptNodeSetup;
struct StateTreeScriptReference;

// 스크립트 객체가 자기 실행 노드에 묻는 것이다(Docs/Design/StateTree 13.8절). 네 종류의 실행 노드가
// 구현한다. 실행 노드와 같이 살고, 스크립트는 노드가 도는 동안만 부른다.
class StateTreeScriptHost {
public:
    StateTreeScriptHost() noexcept = default;
    StateTreeScriptHost(const StateTreeScriptHost&) = delete;
    StateTreeScriptHost& operator=(const StateTreeScriptHost&) = delete;

    // 노드의 객체와 property ref들이다(13.11절). entries는 노드가 도는 동안만 쓴다.
    struct References {
        SharedPtr<StateTreeScriptInstance> object;
        Span<const StateTreeScriptReference> entries;
    };

    virtual const StateTreeScriptNodeSetup& Setup() const noexcept = 0;

    // context는 이 노드의 것이다.
    virtual References FindReferences(StateTreeExecutionContext& context) const noexcept = 0;

    // 객체의 필드를 노드의 outputs로 읽고, 거기 걸린 출력 binding도 복사한다. 출력이 없는 종류는
    // 아무 일도 하지 않는다. context는 이 노드의 것이다.
    virtual void PullOutputs(StateTreeExecutionContext& context) const noexcept;

protected:
    ~StateTreeScriptHost() = default;
};

} // namespace rocks
