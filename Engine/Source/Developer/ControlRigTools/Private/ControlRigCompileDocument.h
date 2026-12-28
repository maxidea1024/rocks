#pragma once

#include <ControlRigTools/ControlRigSourceNode.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::nodegraph {

class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks {

class ControlRigCatalog;

// 컴파일이 읽는 rig 문서 하나다(Docs/Design/ControlRig 16.6절). 접은 노드와 접힌 그래프의 출력에
// 적은 값을 Constant 노드로 바꾼다. 그래야 그래프를 편 뒤에도 값의 타입이 남고, 성분이나 재경유로
// 가는 값을 잃지 않는다. 바꿀 것이 없으면 원래 문서를 그대로 쓴다.
class ControlRigCompileDocument {
public:
    // Constant 노드로 바꾼 값 하나다.
    struct WrittenValue {
        Guid node;
        // 값이 적힌 노드와 핀이다.
        ControlRigSourceNode source;
        Name pin;
    };

    explicit ControlRigCompileDocument(Allocator& allocator) noexcept
        : prepared_(allocator), values_(allocator) {
    }

    ControlRigCompileDocument(const ControlRigCompileDocument&) = delete;
    ControlRigCompileDocument& operator=(const ControlRigCompileDocument&) = delete;

    // document는 정규 순서이고 불변식을 지킨 것이다. 이 객체보다 오래 산다. 오류: 이름과 할당의
    // 오류.
    Result<void> Prepare(const nodegraph::GraphDocument& document, const ControlRigCatalog& catalog,
                         const nodegraph::NodeTypeRegistry& registry) noexcept;

    const nodegraph::GraphDocument& Document() const noexcept {
        return isPrepared_ ? prepared_ : *source_;
    }

    // 값을 바꾼 노드가 아니면 nullptr이다.
    const WrittenValue* FindValue(Guid node) const noexcept;

private:
    // 노드의 핀에 적은 값을 graph에 더한 Constant로 옮긴다.
    Result<void> MoveValues(const nodegraph::GraphReadView& view, const nodegraph::Graph& source,
                            const nodegraph::GraphNode& node, const ControlRigCatalog& catalog,
                            nodegraph::Graph& graph) noexcept;
    Result<void> AddConstant(const nodegraph::PinValueEntry& value, nodegraph::PinTypeId type,
                             const nodegraph::GraphNode& node, const ControlRigCatalog& catalog,
                             NamePool& names, nodegraph::Graph& graph) noexcept;

    const nodegraph::GraphDocument* source_ = nullptr;
    nodegraph::GraphDocument prepared_;
    // 노드의 id 차례다.
    Array<WrittenValue> values_;
    bool isPrepared_ = false;
};

} // namespace rocks
