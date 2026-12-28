#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>

namespace rocks {

// 키가 key인 노드다. properties를 비우면 기본 속성이다. 오류: 등록되지 않은 종류 NotFound, 할당
// 실패.
Result<nodegraph::GraphNode> MakeControlRigNode(const ControlRigCatalog& catalog, StringView key,
                                                Guid id, Span<const uint8> properties,
                                                Allocator& allocator) noexcept;

// node의 pin에 값을 적는다. 적힌 값이 없는 핀이다. 오류: 할당 실패.
Result<void> AddControlRigPinValue(nodegraph::GraphNode& node, Name pin,
                                   Span<const uint8> value) noexcept;

// 그래프 하나에 노드를 더하고 잇는 명령을 만든다. 모두 참조이므로 만드는 동안만 쓴다.
class ControlRigNodeBuilder {
public:
    // 시작 노드가 원점에 있는 새 함수에서 끝의 노드의 자리다.
    static constexpr Vec2 OutputPosition{400.0f, 0.0f};

    ControlRigNodeBuilder(const ControlRigCatalog& catalog, Guid graph,
                          nodegraph::GraphIdSource& ids, Allocator& scratch,
                          nodegraph::GraphCommandList& out) noexcept
        : catalog_(catalog), graph_(graph), ids_(ids), scratch_(scratch), out_(out) {
    }

    // 키가 key인 노드를 더하고 id를 준다. properties를 비우면 기본 속성이다.
    //
    // 오류: 등록되지 않은 종류 NotFound, 발급과 할당의 오류.
    Result<Guid> Add(StringView key, Vec2 position, Span<const uint8> properties = {}) noexcept;

    // 오류: 이름과 할당의 오류.
    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept;

private:
    const ControlRigCatalog& catalog_;
    Guid graph_;
    nodegraph::GraphIdSource& ids_;
    Allocator& scratch_;
    nodegraph::GraphCommandList& out_;
};

} // namespace rocks
