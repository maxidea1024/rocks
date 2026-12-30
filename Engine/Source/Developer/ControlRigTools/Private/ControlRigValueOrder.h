#pragma once

#include "ControlRigGraphTrace.h"
#include "ControlRigLineOrder.h"

#include <Base/Types.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class ControlRigCatalog;

// 접은 그래프와 함수를 서로 바꿀 때 값을 주고받는 차례가 지켜지는지 본다(Docs/Design/ControlRig
// 16.8절). 접은 그래프의 값은 읽을 때 계산하고, 함수는 부를 때 입력을 모두 읽고 부른 뒤에만 출력이
// 있다. 한 번만 쓴다.
class ControlRigValueOrder {
public:
    // 바꾸는 노드의 출력 핀이다. 성분이면 성분의 핀이다.
    struct Output {
        Name pin;
        // 안에서 실행 노드가 낸 값 그대로인지다. 그런 값은 접은 그래프에서도 돈 뒤에만 있다.
        bool isExecuted = false;
    };

    // 문제가 없으면 problem이 None이다.
    struct Found {
        ControlRigConversionProblem problem = ControlRigConversionProblem::None;
        ControlRigGraphPin at;
    };

    // node는 바꾸는 노드이고 그 pin은 실행 입력이다. 실행하지 않는 것이면 pin이 비어 있다. trace의
    // scope는 접히지 않은 그래프다.
    ControlRigValueOrder(const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog,
                         ControlRigGraphTrace& trace, const ControlRigGraphPin& node,
                         Allocator& scratch) noexcept
        : view_(view), catalog_(catalog), trace_(trace), node_(node),
          order_(view, catalog, trace, scratch), scratch_(scratch), seen_(scratch),
          readers_(scratch) {
    }

    // 출력을 읽는 노드가 모두 node의 뒤에 도는지 본다. inputs는 부를 때 읽을 입력이다. 오류: 할당
    // 실패.
    Result<Found> CheckOutputs(Span<const Output> outputs, Span<const Name> inputs) noexcept;

    // CheckOutputs 뒤에 부른다. 입력에 값을 주는 실행 노드가 모두 부르기 앞에 도는지 본다. 값
    // 함수면 출력을 읽는 노드마다 부른다.
    Result<Found> CheckInputs(Span<const Name> inputs) noexcept;

private:
    // node의 출력 output에서 값 노드들을 지나 닿는 실행 노드를 본다.
    Result<Found> CheckOutput(const Output& output, Span<const Name> inputs) noexcept;
    // 값이 닿은 핀 to를 본다. 값 노드면 그 출력을 open에 더한다.
    Result<Found> CheckTarget(const ControlRigGraphPin& to, bool isExecuted,
                              Array<ControlRigGraphPin>& open) noexcept;
    // 입력 input에 값을 주는 실행 노드 source를 본다.
    Result<Found> CheckSource(const ControlRigGraphPin& source, Name input) noexcept;
    // 처음 보는 노드인지다.
    Result<bool> See(const nodegraph::GraphNode& node) noexcept;

    const nodegraph::GraphReadView& view_;
    const ControlRigCatalog& catalog_;
    ControlRigGraphTrace& trace_;
    const ControlRigGraphPin node_;
    ControlRigLineOrder order_;
    Allocator& scratch_;
    // 열쇠는 문서의 노드의 주소다.
    HashSet<usize> seen_;
    // 출력을 읽는 실행 노드의 실행 입력이다.
    Array<ControlRigGraphPin> readers_;
};

} // namespace rocks
