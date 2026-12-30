#pragma once

#include "AttributeNode.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::detail {

// 수치를 살아 있는 채로 읽어 자기 크기를 정하는 것이다(잡은 값이 snapshot이 아닌 효과 —
// Docs/Design/Abilities 4.5절). 읽는 수치의 AttributeNode::dependents에 자기를 넣고, 사라지기 전에
// 뺀다.
class IAttributeDependent {
public:
    // 크기가 바뀌면 다시 세야 할 수치를 out 뒤에 더한다. 다른 컴포넌트의 것이어도 된다. 오류: 할당
    // 실패.
    virtual Result<void> CollectOutputs(Array<AttributeNode*>& out) const noexcept = 0;

    // 읽는 수치를 모두 센 뒤에 한 번 부른다. 크기를 다시 셈해
    // AttributeTable::UpdateContribution으로 넣는다.
    virtual void Refresh() noexcept = 0;

    // 고리의 Error에 적을 이름이다.
    virtual Result<void> Describe(StringBuilderBase& out) const noexcept = 0;

    AttributeVisit visit = AttributeVisit::None;
    // 읽는 수치가 이번에 바뀌었다.
    bool stale = false;
    // 고리를 닫아 이번에는 앞의 크기를 그대로 쓴다.
    bool frozen = false;
    // 지금 고리에 들었고 이미 알렸다.
    bool cycleReported = false;
    // 이번에 찾은 고리에 들었다.
    bool inCycle = false;

protected:
    ~IAttributeDependent() = default;
};

} // namespace rocks::detail
