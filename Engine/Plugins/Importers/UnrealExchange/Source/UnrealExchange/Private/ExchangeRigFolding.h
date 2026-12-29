#pragma once

#include "ExchangeRigDraft.h"
#include "ExchangeRigGraphSource.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::exchange_detail {

// 펴서 옮긴 그래프를 UE에서 접혀 있던 대로 다시 접는다(Docs/Design/UnrealExchange 27.11절).
// 안쪽부터 접고, 제목은 접은 노드의 이름이다. 접을 수 없는 것은 펼친 채로 둔다: 노드가 없거나,
// 이벤트가 들었거나, NodeGraph가 받지 않는 경계(핀이 너무 많은 것)다.
class ExchangeRigFolding {
public:
    struct Input {
        const ExchangeRigGraphSource& source;
        const ExchangeRigDraft& draft;
        const nodegraph::NodeTypeRegistry& registry;
        // 에셋의 UE 경로다.
        StringView asset;
        // UE 그래프마다 노드의 자리에 더한 값이다.
        Span<const Vec2> offsets;
    };

    // input이 가리키는 것은 이 객체보다 오래 산다.
    ExchangeRigFolding(const Input& input, Allocator& allocator) noexcept
        : input_(input), allocator_(allocator), members_(allocator) {
    }

    ExchangeRigFolding(const ExchangeRigFolding&) = delete;
    ExchangeRigFolding& operator=(const ExchangeRigFolding&) = delete;

    // draft를 쓴 정규 순서의 문서를 접는다. places는 UE 그래프마다 그 노드들이 있는 Rocks의
    // 그래프이고, 접으면 바뀐다. 접은 것이 하나라도 있으면 참이다. 끝난 문서는 정규 순서가 아닐 수
    // 있다. 오류: 할당 실패, 깨진 문서 InvalidArgument.
    Result<bool> Run(nodegraph::GraphDocument& document, nodegraph::GraphDocumentLayout& layout,
                     Span<Guid> places) noexcept;

private:
    // UE 그래프마다 접을 노드들을 모은다.
    Result<void> FindMembers() noexcept;
    bool HasEvent(uint32 graph) const noexcept;
    uint32 DepthOf(uint32 graph) const noexcept;
    // graph를 담은 UE 그래프다.
    uint32 ParentOf(uint32 graph) const noexcept {
        return input_.source.Nodes()[input_.source.Graphs()[graph].owner].graph;
    }

    Input input_;
    Allocator& allocator_;
    // UE 그래프마다 지금 그 자리에 있는 Rocks 노드다. 접은 것은 접힌 노드 하나다.
    Array<Array<Guid>> members_;
};

} // namespace rocks::exchange_detail
