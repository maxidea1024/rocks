#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class ControlRigFunctionRebase;

// 그래프와 그 안의 접힌 그래프를 새 id로 복사하는 명령을 만든다. 다른 문서의 것이어도 된다. 노드의
// 속성은 rebase가 고친다.
//
// Prepare로 옮길 것을 모두 더한 뒤 Write를 한 번 부른다. source와 layout은 Write까지 산다.
class ControlRigGraphCopy {
public:
    // layout은 source의 배치다. 없으면 원점에 놓는다.
    ControlRigGraphCopy(const nodegraph::GraphReadView& source,
                        const nodegraph::GraphDocumentLayout* layout, nodegraph::GraphIdSource& ids,
                        Allocator& allocator) noexcept
        : source_(source), layout_(layout), ids_(ids), graphs_(allocator), nodes_(allocator) {
    }

    // from의 노드를 이 문서의 그래프 to에 넣는다. to는 부르는 쪽이 만든다. skipped의 노드와 그
    // 연결은 빼놓는다. 고칠 수 없는 노드가 있으면 까닭과 자리를 준다.
    //
    // 오류: 발급과 할당의 오류.
    Result<ControlRigConversionResult> Prepare(const nodegraph::Graph& from, Guid to,
                                               Span<const Guid> skipped,
                                               const ControlRigFunctionRebase& rebase) noexcept;

    // 옮길 노드 from의 속성을 rebase가 정한 것 대신 properties로 한다. 오류: 옮기지 않는 노드
    // NotFound.
    Result<void> SetProperties(Guid from, Array<uint8> properties) noexcept;

    // 옮긴 노드의 새 id다. 옮기지 않은 노드면 비어 있다. Prepare 뒤에 부른다.
    Guid NodeOf(Guid from) const noexcept;

    // 접힌 그래프와 노드와 연결과 주석을 더하는 명령이다. Prepare에 준 to는 앞에서 만든다. 오류:
    // 발급과 할당의 오류.
    Result<void> Write(nodegraph::GraphCommandList& out) noexcept;

private:
    struct GraphEntry {
        const nodegraph::Graph* from = nullptr;
        Guid to;
        // Prepare에 준 그래프인지다.
        bool isRoot = false;
    };

    struct NodeEntry {
        explicit NodeEntry(Allocator& allocator) noexcept : properties(allocator) {
        }

        const nodegraph::GraphNode* from = nullptr;
        Guid graph;
        Guid sourceGraph;
        Guid to;
        // 비어 있으면 원래 속성이다.
        Array<uint8> properties;
    };

    // 옮길 노드 from의 자리다. 없으면 nodes_의 크기다.
    usize IndexOf(Guid from) const noexcept;
    Result<void> WriteNode(const NodeEntry& entry, nodegraph::GraphCommandList& out) noexcept;
    Result<void> WriteGraph(const GraphEntry& entry, nodegraph::GraphCommandList& out) noexcept;
    Result<void> WriteComments(const GraphEntry& entry, nodegraph::GraphCommandList& out) noexcept;

    const nodegraph::GraphReadView& source_;
    const nodegraph::GraphDocumentLayout* const layout_;
    nodegraph::GraphIdSource& ids_;
    Array<GraphEntry> graphs_;
    // 원래 id의 차례다.
    Array<NodeEntry> nodes_;
};

} // namespace rocks
