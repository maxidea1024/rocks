#pragma once

#include "ControlRigGraphTrace.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class ControlRigCatalog;

// 실행 줄에서 기준 노드와 견준 다른 실행 노드의 자리다. 컴파일러가 블록을 여닫는 규칙
// (Docs/Design/ControlRig 8.7절)과 같다.
enum class ControlRigOrder : uint8 {
    // 이벤트에서 닿지 않아 돌지 않는다.
    NotExecuted,
    // 다른 이벤트에 있거나, 기준 노드가 돌지 않는다.
    Unrelated,
    Self,
    // 기준 노드보다 앞에서 돈다. 돌지 않을 수도 있다.
    Before,
    // 뒤에서 돌고, 그때는 기준 노드가 언제나 돌았다.
    After,
    // 뒤에서 돌지만 기준 노드가 갈래나 반복의 안에 있어 돌지 않았을 수 있다.
    MaybeAfter
};

// 그래프의 실행 노드들이 도는 차례를 견준다. trace의 scope는 접히지 않은 그래프다. 접힌 그래프 안의
// 노드도 된다.
class ControlRigLineOrder {
public:
    ControlRigLineOrder(const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog,
                        const ControlRigGraphTrace& trace, Allocator& scratch) noexcept
        : view_(view), catalog_(catalog), trace_(trace), steps_(scratch), orders_(scratch),
          path_(scratch) {
    }

    // 기준 노드를 정한다. execute는 그 실행 입력의 핀이다. 접은 노드도 된다. 오류: 할당 실패.
    Result<void> SetOrigin(const ControlRigGraphPin& execute) noexcept;

    // 기준 노드가 이벤트에서 닿는지다.
    bool IsOriginExecuted() const noexcept {
        return isExecuted_;
    }

    // node는 접은 노드가 아닌 실행 노드다. 오류: 할당 실패.
    Result<ControlRigOrder> OrderOf(ControlRigGraphPin node) noexcept;

private:
    // 기준 노드의 앞에서 도는 노드 하나다.
    struct Step {
        // 기준 노드로 이어지는 실행 출력이다. 기준 노드 자신이면 비어 있다.
        Name pin;
        // 기준 노드의 바로 앞인지다.
        bool isPrevious = false;
        // 여기서 기준 노드까지 갈래나 반복의 몸통을 지나는지다.
        bool isConditional = false;
    };

    // node의 앞에서 도는 노드의 실행 출력이다. 줄의 시작이면 비어 있다. 핀을 셀 수 없는 노드도 줄의
    // 시작으로 본다.
    Result<ControlRigGraphPin> PreviousOf(const ControlRigGraphPin& node) const noexcept;
    // 실행 줄의 시작인 노드가 이벤트나 함수의 시작인지다.
    bool IsStart(const nodegraph::GraphNode& node) const noexcept;
    // pin에 이은 노드가 돌지 않을 수도, 여러 번 돌 수도 있는지다.
    bool IsConditional(const ControlRigGraphPin& pin) const noexcept;
    // left와 right는 한 노드의 실행 출력이다. left에 이은 것을 먼저 도는지다.
    Result<bool> IsEarlier(const ControlRigGraphPin& left, Name right) const noexcept;
    // 앞의 노드 previous가 기준 노드의 줄에 있을 때의 자리다.
    Result<ControlRigOrder> OrderFrom(const ControlRigGraphPin& previous,
                                      const Step& step) const noexcept;

    const nodegraph::GraphReadView& view_;
    const ControlRigCatalog& catalog_;
    const ControlRigGraphTrace& trace_;
    // 기준 노드와 그 앞의 노드들이다. 열쇠는 문서의 노드의 주소다.
    HashMap<usize, Step> steps_;
    // 이미 구한 자리다.
    HashMap<usize, ControlRigOrder> orders_;
    Array<usize> path_;
    bool isExecuted_ = false;
};

} // namespace rocks
