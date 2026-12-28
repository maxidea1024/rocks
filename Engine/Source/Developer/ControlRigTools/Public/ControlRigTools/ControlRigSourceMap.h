#pragma once

#include <ControlRigTools/ControlRigSourceNode.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 프로그램의 번호가 문서의 어느 노드에서 왔는지다(Docs/Design/ControlRig 8.8절). 편집기가 실행
// 오류를 노드에 표시하고 도는 자리를 보일 때 쓴다. 프로그램에는 들어가지 않는다.
//
// 사용 예:
//   ControlRigSourceMap map(allocator);
//   auto compiled = CompileControlRigGraph(input, allocator, diagnostics, program, &map);
//   ...
//   for (const RigNodeFailure& failure : runner.Failures()) {
//       if (failure.node != RigNodeFailure::NoNode) { Mark(map.nodes[failure.node]); }
//   }
struct ControlRigSourceMap {
    explicit ControlRigSourceMap(Allocator& allocator) noexcept
        : nodes(allocator), instructions(allocator), calls(allocator) {
    }

    void Clear() noexcept {
        program = ContentHash();
        nodes.Clear();
        instructions.Clear();
        calls.Clear();
    }

    // 프로그램 바이트의 해시다. 도는 프로그램이 이 문서의 것인지 견준다.
    ContentHash program;
    // RigProgramTables::nodes의 순서다. 문서의 노드 하나가 여러 번 나올 수 있다.
    Array<ControlRigSourceNode> nodes;
    // RigProgramTables::instructions의 순서다. 이벤트의 끝은 이벤트 노드다.
    Array<ControlRigSourceNode> instructions;
    // 펼친 함수마다 그것을 부르는 노드다. 저마다의 call이 바깥 함수를 가리키므로 부른 길을 모두
    // 따라갈 수 있다.
    Array<ControlRigSourceNode> calls;
};

} // namespace rocks
