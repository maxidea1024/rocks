#pragma once

#include "ExchangeRigContext.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// UE 그래프의 역할이다(Docs/Design/UnrealExchange 27.3절).
enum class ExchangeRigGraphRole : uint8 {
    Event,
    Function,
    Collapse
};

// UE 노드의 종류다. 이름은 덤프의 kind와 같다.
enum class ExchangeRigNodeKind : uint8 {
    Unit,
    Dispatch,
    Variable,
    FunctionReference,
    FunctionEntry,
    FunctionReturn,
    Collapse,
    Aggregate,
    Reroute,
    Comment,
    Enum,
    InvokeEntry,
    Unknown
};

enum class ExchangeRigPinDirection : uint8 {
    Input,
    Output,
    // 노드가 이어진 변수를 고친다.
    IO,
    // 상수만 받는다.
    Visible
};

// UE 노드의 뿌리 핀 하나다. 글자와 값은 문서를 가리킨다.
struct ExchangeRigSourcePin {
    StringView name;
    ExchangeRigPinDirection direction = ExchangeRigPinDirection::Input;
    bool isExecute = false;
    bool isWildcard = false;
    // type, typeObject, isArray, value가 있는 객체다.
    JsonValue json;
};

struct ExchangeRigSourceNode {
    StringView name;
    ExchangeRigNodeKind kind = ExchangeRigNodeKind::Unknown;
    // 계산을 정하는 구조의 이름이다. 예: "/Script/ControlRig.RigUnit_SetTransform"
    StringView type;
    Vec2 position;
    uint32 graph = 0;
    uint32 firstPin = 0;
    uint32 pinCount = 0;
    // 종류마다 더 있는 칸을 읽을 때 쓴다.
    JsonValue json;
};

// 핀의 한 자리다. path는 핀 안의 자리이고 핀 전체면 비어 있다. 예: "Translation.X", "0.Weight"
struct ExchangeRigPinPlace {
    uint32 node = 0;
    // 노드 안의 번호가 아니라 Pins()의 번호다.
    uint32 pin = 0;
    StringView path;
};

struct ExchangeRigSourceLink {
    ExchangeRigPinPlace from;
    ExchangeRigPinPlace to;
};

struct ExchangeRigSourceGraph {
    StringView path;
    ExchangeRigGraphRole role = ExchangeRigGraphRole::Event;
    uint32 firstNode = 0;
    uint32 nodeCount = 0;
    uint32 firstLink = 0;
    uint32 linkCount = 0;
    JsonValue json;
};

// 덤프의 그래프(data.graphs)를 읽어 이름을 번호로 바꾼 것이다. 변환은 이것만 본다. 문서는 이
// 객체보다 오래 산다.
//
//   ExchangeRigGraphSource source(allocator);
//   if (auto read = source.Read(Member(data, "graphs"), context); !read) { return read; }
//   for (const ExchangeRigSourceNode& node : source.NodesOf(source.Graphs()[0])) { ... }
class ExchangeRigGraphSource {
public:
    // 넘으면 깨진 문서다. UE의 큰 rig도 노드가 수천 개다.
    static constexpr usize MaxNodes = 262144;
    static constexpr usize MaxPins = 4194304;
    static constexpr usize MaxLinks = 4194304;

    explicit ExchangeRigGraphSource(Allocator& allocator) noexcept
        : allocator_(&allocator), graphs_(allocator), nodes_(allocator), pins_(allocator),
          links_(allocator), linksByTarget_(allocator) {
    }

    // 없는 값은 그래프가 없는 것이다. 오류: 형식이 틀림(context에 알린다) CorruptData, OutOfMemory.
    Result<void> Read(JsonValue graphs, ExchangeRigContext& context) noexcept;

    Span<const ExchangeRigSourceGraph> Graphs() const noexcept {
        return graphs_.View();
    }

    // 이름이 types 가운데 하나인 노드가 어느 그래프에든 있는지다. 앞의 "/Script/…."은 뗀 이름이다.
    bool HasNode(Span<const StringView> types) const noexcept;

    Span<const ExchangeRigSourceNode> Nodes() const noexcept {
        return nodes_.View();
    }

    Span<const ExchangeRigSourcePin> Pins() const noexcept {
        return pins_.View();
    }

    Span<const ExchangeRigSourceNode> NodesOf(const ExchangeRigSourceGraph& graph) const noexcept {
        return Nodes().Slice(graph.firstNode, graph.nodeCount);
    }

    Span<const ExchangeRigSourcePin> PinsOf(const ExchangeRigSourceNode& node) const noexcept {
        return Pins().Slice(node.firstPin, node.pinCount);
    }

    Span<const ExchangeRigSourceLink> LinksOf(const ExchangeRigSourceGraph& graph) const noexcept {
        return links_.View().Slice(graph.firstLink, graph.linkCount);
    }

    // pin(Pins()의 번호)과 그 안으로 들어오는 연결의 번호들이다. 글자의 차례다.
    Span<const uint32> LinksInto(uint32 pin) const noexcept;
    // LinksInto 가운데 받는 자리가 path이거나 글자의 차례로 그 뒤인 것들이다.
    Span<const uint32> LinksFrom(uint32 pin, StringView path) const noexcept;

    const ExchangeRigSourceLink& Link(uint32 index) const noexcept {
        return links_[index];
    }

    // node의 뿌리 핀이다. 대소문자를 가리지 않는다. 없으면 nullptr이다.
    const ExchangeRigSourcePin* FindPin(const ExchangeRigSourceNode& node,
                                        StringView name) const noexcept;

private:
    using NodeMap = HashMap<StringView, uint32>;

    Result<void> ReadGraph(JsonValue item, ExchangeRigContext& context) noexcept;
    Result<void> ReadNode(JsonValue item, NodeMap& byName, ExchangeRigContext& context) noexcept;
    Result<void> ReadPin(JsonValue item, const ExchangeRigSourceNode& node,
                         ExchangeRigContext& context) noexcept;
    Result<void> ReadLink(JsonValue item, const NodeMap& byName,
                          ExchangeRigContext& context) noexcept;
    bool FindPlace(StringView text, const NodeMap& byName, ExchangeRigPinPlace& out) const noexcept;
    Result<void> IndexLinks() noexcept;

    Allocator* allocator_;
    Array<ExchangeRigSourceGraph> graphs_;
    Array<ExchangeRigSourceNode> nodes_;
    Array<ExchangeRigSourcePin> pins_;
    Array<ExchangeRigSourceLink> links_;
    // links_의 번호를 받는 핀의 차례로 늘어놓은 것이다.
    Array<uint32> linksByTarget_;
};

} // namespace rocks::exchange_detail
