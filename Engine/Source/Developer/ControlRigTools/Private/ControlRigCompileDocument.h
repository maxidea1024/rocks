#pragma once

#include <Base/Guid.h>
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
class ControlRigCompileLibrary;

// 컴파일이 읽는 rig 문서 하나다(Docs/Design/ControlRig 16.6절). 컴파일하기 좋게 둘을 고친다. 고칠
// 것이 없으면 원래 문서를 그대로 쓴다.
//
// - 함수를 부르는 노드의 핀을 함수의 지금 것으로 바꾼다(16.5절).
// - 접은 노드와 접힌 그래프의 출력에 적은 값을 Constant 노드로 바꾼다. 그래야 그래프를 편 뒤에도
//   값의 타입이 남고, 성분이나 재경유로 가는 값을 잃지 않는다.
class ControlRigCompileDocument {
public:
    // Constant 노드로 바꾼 값 하나다.
    struct WrittenValue {
        Guid node;
        // 값이 적힌 노드와 핀이다.
        ControlRigSourceNode source;
        Name pin;
    };

    // 함수가 타입을 바꿔 적은 값을 버린 핀이다.
    struct DroppedValue {
        Guid node;
        Name pin;
    };

    // asset은 문서가 든 rig다.
    ControlRigCompileDocument(const nodegraph::GraphDocument& document, Guid asset,
                              Allocator& allocator) noexcept
        : source_(document), asset_(asset), prepared_(allocator), values_(allocator),
          dropped_(allocator) {
    }

    ControlRigCompileDocument(const ControlRigCompileDocument&) = delete;
    ControlRigCompileDocument& operator=(const ControlRigCompileDocument&) = delete;

    // 문서는 정규 순서이고 불변식을 지킨 것이다. 오류: 이름과 할당의 오류.
    Result<void> Prepare(const ControlRigCompileLibrary& library) noexcept;

    const nodegraph::GraphDocument& Document() const noexcept {
        return isPrepared_ ? prepared_ : source_;
    }

    // 고치기 전의 문서다.
    const nodegraph::GraphDocument& Source() const noexcept {
        return source_;
    }

    Guid Asset() const noexcept {
        return asset_;
    }

    // 값을 바꾼 노드가 아니면 nullptr이다.
    const WrittenValue* FindValue(Guid node) const noexcept;

    Span<const DroppedValue> DroppedValues() const noexcept {
        return dropped_.View();
    }

private:
    // 고칠 첫 자리에서 문서를 복사한다.
    Result<void> BeginEdit() noexcept;
    Result<void> RefreshCall(const ControlRigCompileLibrary& library, usize graph,
                             usize node) noexcept;
    // 타입이 달라진 입력에 적은 값을 버린다.
    Result<void> DropValues(const ControlRigCompileLibrary& library, Span<const uint8> properties,
                            nodegraph::GraphNode& node) noexcept;
    // 노드의 핀에 적은 값을 graph에 더한 Constant로 옮긴다.
    Result<void> MoveValues(const ControlRigCompileLibrary& library, usize graph,
                            const nodegraph::GraphNode& node) noexcept;
    Result<void> AddConstant(const ControlRigCompileLibrary& library,
                             const nodegraph::PinValueEntry& value, nodegraph::PinTypeId type,
                             const nodegraph::GraphNode& node, nodegraph::Graph& graph) noexcept;

    const nodegraph::GraphDocument& source_;
    const Guid asset_;
    nodegraph::GraphDocument prepared_;
    // 노드의 id 차례다.
    Array<WrittenValue> values_;
    Array<DroppedValue> dropped_;
    bool isPrepared_ = false;
};

} // namespace rocks
