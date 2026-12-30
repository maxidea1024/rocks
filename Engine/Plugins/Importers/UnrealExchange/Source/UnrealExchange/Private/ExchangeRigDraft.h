#pragma once

#include "ExchangeRigIndex.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigValue.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigNodePinList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::exchange_detail {

// 만드는 Rocks 노드의 핀 하나다. 핀의 이름은 문서의 것이다. 예: "Value.Translation", "Values.Out"
struct ExchangeRigPort {
    uint32 node = ExchangeRigNone;
    Name pin;
};

struct ExchangeRigDraftEdge {
    ExchangeRigPort from;
    ExchangeRigPort to;
};

// 새 노드를 만들게 한 UE 노드다. 노드의 id와 자리가 여기서 나온다. 글은 문서를 가리킨다.
struct ExchangeRigOwner {
    // UE 노드의 번호다.
    uint32 node = ExchangeRigNone;
    // 만든 노드가 들어갈 함수의 UE 그래프다. ExchangeRigNone이면 주 그래프다.
    uint32 function = ExchangeRigNone;
    StringView graph;
    StringView name;
    Vec2 position;
};

// 만드는 중인 Rocks의 주 그래프와 함수의 그래프들이다. 노드를 번호로 다루고, 다 만들면 그래프마다
// 문서로 쓴다. 연결의 두 끝은 같은 그래프에 있어야 한다.
//
//   ExchangeRigDraft draft(catalog, assetPath, allocator);
//   draft.SetOwner({node, ExchangeRigNone, graph.path, source.name, source.position});
//   auto branch = draft.Add(ControlRigBranchNodeKey);
//   if (!branch) { return Result<void>::Failure(branch.Error()); }
//   return draft.Connect(event, "Then", branch.Value(), "Execute");
//
// 노드의 id는 (에셋, 그래프, UE 노드, 노드의 키, 그 UE 노드가 만든 같은 키의 몇 번째인지)의
// 해시다. 바뀌지 않은 rig를 다시 임포트하면 같다.
class ExchangeRigDraft {
public:
    // catalog와 asset은 이 객체보다 오래 산다.
    ExchangeRigDraft(const ControlRigCatalog& catalog, StringView asset,
                     Allocator& allocator) noexcept
        : catalog_(catalog), asset_(asset), allocator_(allocator), nodes_(allocator),
          infos_(allocator), edges_(allocator), counts_(allocator), orders_(allocator),
          byId_(allocator), pins_(allocator, catalog.PinTypes()) {
    }

    ExchangeRigDraft(const ExchangeRigDraft&) = delete;
    ExchangeRigDraft& operator=(const ExchangeRigDraft&) = delete;

    void SetOwner(const ExchangeRigOwner& owner) noexcept {
        owner_ = owner;
    }

    const ExchangeRigOwner& Owner() const noexcept {
        return owner_;
    }

    // 지금 주인의 노드를 더하고 번호를 준다. properties를 비우면 기본 속성이다. 오류: 등록되지 않은
    // 종류 NotFound, 할당 실패.
    Result<uint32> Add(StringView key, Span<const uint8> properties = {}) noexcept;

    Result<ExchangeRigPort> Port(uint32 node, StringView pin) const noexcept;
    // port의 핀 이름 뒤에 ".part"를 붙인 핀이다.
    Result<ExchangeRigPort> Part(const ExchangeRigPort& port, StringView part) const noexcept;

    Result<void> Connect(const ExchangeRigPort& from, const ExchangeRigPort& to) noexcept {
        return edges_.TryPushBack(ExchangeRigDraftEdge{from, to});
    }

    Result<void> Connect(uint32 from, StringView fromPin, uint32 to, StringView toPin) noexcept;

    // 적힌 값이 없는 입력 핀에 값을 적는다. 비어 있는 값이면 적지 않는다.
    Result<void> SetValue(const ExchangeRigPort& port, const ControlRigValue& value) noexcept;

    // 핀이 바뀌지 않는 속성을 바꾼다. 오류: 할당 실패.
    Result<void> SetProperties(uint32 node, Span<const uint8> properties) noexcept;

    // 핀의 타입이다. 그런 핀이 없으면 UnresolvedPinType이다. 오류: 할당 실패.
    Result<nodegraph::PinTypeId> PinType(const ExchangeRigPort& port) const noexcept;
    // node의 핀들이다. 다음에 PinType이나 PinsOf를 부를 때까지 유효하다.
    Result<Span<const ControlRigNodePin>> PinsOf(uint32 node) const noexcept;

    uint32 NodeCount() const noexcept {
        return static_cast<uint32>(nodes_.Size());
    }

    uint32 OwnerOf(uint32 node) const noexcept {
        return infos_[node].owner.node;
    }

    // node가 들어갈 함수의 UE 그래프다. 주 그래프면 ExchangeRigNone이다.
    uint32 FunctionOf(uint32 node) const noexcept {
        return infos_[node].owner.function;
    }

    Guid IdOf(uint32 node) const noexcept {
        return nodes_[node].id;
    }

    // 새 노드의 주인을 node의 주인으로 바꾼다.
    void SetOwnerOf(uint32 node) noexcept {
        owner_ = infos_[node].owner;
    }

    Name TypeOf(uint32 node) const noexcept {
        return nodes_[node].type;
    }

    // 없으면 ExchangeRigNone이다.
    uint32 Find(Guid id) const noexcept {
        const uint32* const found = byId_.Find(id);
        return found != nullptr ? *found : ExchangeRigNone;
    }

    Span<const ExchangeRigDraftEdge> Edges() const noexcept {
        return edges_.View();
    }

    // port에서 나가거나(isOutput) port로 들어오는 첫 연결의 번호다. 없으면 ExchangeRigNone이다.
    uint32 FindEdge(const ExchangeRigPort& port, bool isOutput) const noexcept;

    void SetEdgeSource(uint32 edge, const ExchangeRigPort& from) noexcept {
        edges_[edge].from = from;
    }

    // 연결을 없앤다. 뒤의 번호는 하나씩 당겨진다.
    void RemoveEdge(uint32 edge) noexcept {
        (void)edges_.TryRemoveAt(edge);
    }

    // 함수 function(주 그래프면 ExchangeRigNone)의 노드와 연결로 graph와 layout을 채운다. 둘 다
    // 비어 있어야 한다. 이 객체는 그대로라 고쳐서 다시 쓸 수 있다. 차례는 정해지지 않았으므로
    // CanonicalizeGraphDocument로 맞춘다. 오류: 할당 실패.
    Result<void> Write(uint32 function, nodegraph::Graph& graph,
                       nodegraph::GraphLayout& layout) const noexcept;

    const ControlRigCatalog& Catalog() const noexcept {
        return catalog_;
    }

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

private:
    struct Info {
        ExchangeRigOwner owner;
        // 이 주인이 앞에 만든 노드의 수다.
        uint32 order = 0;
    };

    const ControlRigCatalog& catalog_;
    StringView asset_;
    Allocator& allocator_;
    ExchangeRigOwner owner_;
    Array<nodegraph::GraphNode> nodes_;
    Array<Info> infos_;
    Array<ExchangeRigDraftEdge> edges_;
    // 이름을 해시한 값마다 만든 노드의 수다.
    HashMap<Guid, uint32> counts_;
    // 주인마다 만든 노드의 수다.
    HashMap<uint32, uint32> orders_;
    HashMap<Guid, uint32> byId_;
    // pinsNode_의 핀이다. 노드가 만들어진 뒤에 바뀌지 않는다.
    mutable ControlRigNodePinList pins_;
    mutable uint32 pinsNode_ = ExchangeRigNone;
};

} // namespace rocks::exchange_detail
