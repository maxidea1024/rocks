#pragma once

#include "ControlRigFunctionRebase.h"
#include "ControlRigGraphCopy.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class ControlRigCatalog;

// 다른 rig의 함수를 이 문서로 복사하는 명령을 만든다(BuildLocalizeFunctionCommands). 한 번만 쓴다.
class ControlRigFunctionLocalize {
public:
    // 모두 참조이므로 만드는 동안만 쓴다.
    struct Source {
        // 부르는 노드가 있는 문서다.
        const nodegraph::GraphReadView& view;
        const nodegraph::Graph& graph;
        const nodegraph::GraphNode& call;
        // 함수가 든 문서와 그 배치다.
        const nodegraph::GraphReadView& functionView;
        const nodegraph::GraphDocumentLayout* functionLayout;
        const ControlRigFunctionNodes& function;
    };

    // self는 이 문서의 rig이고 asset은 함수가 든 rig다. 둘은 다르다.
    ControlRigFunctionLocalize(const ControlRigCatalog& catalog, const Source& source, Guid self,
                               Guid asset, nodegraph::GraphIdSource& ids,
                               nodegraph::GraphCommandList& out) noexcept
        : catalog_(catalog), source_(source), self_(self), asset_(asset), ids_(ids), out_(out),
          allocator_(out.GetAllocator()), rebase_(catalog, self, asset, allocator_),
          copy_(source.functionView, source.functionLayout, ids, allocator_),
          functions_(allocator_) {
    }

    Result<ControlRigConversionResult> Build() noexcept;

private:
    // 복사할 함수다.
    struct Function {
        explicit Function(Allocator& allocator) noexcept : name(allocator) {
        }

        ControlRigFunctionNodes nodes;
        Guid to;
        // 이 문서에서 겹치지 않는 이름이다.
        String name;
    };

    // 참이면 이어서 한다. 거짓이면 까닭이 result_에 있다.
    using Checked = Result<bool>;

    // 읽을 수 없는 함수나 부르는 노드다. 할당 실패만 오류다.
    Checked Unreadable(ErrorCode error) noexcept;
    // 부르는 함수를 따라가며 복사할 것을 모은다.
    Checked Collect() noexcept;
    Checked CollectCalls(const nodegraph::Graph& function) noexcept;
    Result<void> Add(const ControlRigFunctionNodes& nodes) noexcept;
    bool IsAdded(Guid function) const noexcept;
    // 새 이름과 id를 정한다.
    Checked ChooseNames() noexcept;
    Checked Prepare() noexcept;
    // 새 이름을 적은 Function Input의 속성이다.
    Result<Array<uint8>> RenamedInput(const Function& function) const noexcept;
    Result<void> Write() noexcept;
    // 이 문서의 부르는 노드를 사본으로 돌린다.
    Result<void> Redirect(const nodegraph::Graph& graph, const nodegraph::GraphNode& node) noexcept;

    const ControlRigCatalog& catalog_;
    const Source source_;
    const Guid self_;
    const Guid asset_;
    nodegraph::GraphIdSource& ids_;
    nodegraph::GraphCommandList& out_;
    Allocator& allocator_;
    ControlRigFunctionRebase rebase_;
    ControlRigGraphCopy copy_;
    // 첫째가 source_의 함수다.
    Array<Function> functions_;
    ControlRigConversionResult result_;
};

} // namespace rocks
