#include "ExchangeRigGraphSource.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>

#include "ExchangeRigNodeTraits.h"

namespace rocks::exchange_detail {

namespace exchange_rig_graph_source {

using Row = ExchangeControlRigRow;

constexpr StringView RoleNames[] = {"Event", "Function", "Collapse"};
static_assert(static_cast<usize>(ExchangeRigGraphRole::Collapse) == 2,
              "the graph roles must follow ExchangeRigGraphRole");

constexpr StringView KindNames[] = {
    "Unit",     "Dispatch",  "Variable", "FunctionReference", "FunctionEntry", "FunctionReturn",
    "Collapse", "Aggregate", "Reroute",  "Comment",           "Enum",          "InvokeEntry",
};
static_assert(sizeof(KindNames) / sizeof(KindNames[0]) ==
                  static_cast<usize>(ExchangeRigNodeKind::Unknown),
              "the node kinds must follow ExchangeRigNodeKind");

constexpr StringView DirectionNames[] = {"Input", "Output", "IO", "Visible"};
static_assert(static_cast<usize>(ExchangeRigPinDirection::Visible) == 3,
              "the pin directions must follow ExchangeRigPinDirection");

constexpr StringView GraphsPlace = "data.graphs";

bool ReadPosition(JsonValue value, Vec2& out) noexcept {
    if (!value.IsValid()) {
        return true;
    }

    double x = 0.0;
    double y = 0.0;
    if (!OptArray(value) || value.Size() != 2 || !Number(value.At(0), x) ||
        !Number(value.At(1), y)) {
        return false;
    }

    out = Vec2(static_cast<float>(x), static_cast<float>(y));
    return true;
}

// left가 right보다 앞인지다. 같은 핀이면 자리의 글자를 본다.
bool ComesBefore(const ExchangeRigPinPlace& left, const ExchangeRigPinPlace& right) noexcept {
    return left.pin != right.pin ? left.pin < right.pin
                                 : StringView::CompareBytes(left.path, right.path) < 0;
}

} // namespace exchange_rig_graph_source

Result<void> ExchangeRigGraphSource::Read(JsonValue graphs, ExchangeRigContext& context) noexcept {
    using namespace exchange_rig_graph_source;

    if (auto read = context.ForEach(
            graphs, Row::Graphs, GraphsPlace,
            [&](JsonValue item, usize) noexcept { return ReadGraph(item, context); });
        !read) {
        return read;
    }

    return IndexLinks();
}

Result<void> ExchangeRigGraphSource::ReadGraph(JsonValue item,
                                               ExchangeRigContext& context) noexcept {
    using namespace exchange_rig_graph_source;

    ExchangeRigSourceGraph graph;
    graph.json = item;
    StringView role;
    if (!ReadString(Member(item, "path"), graph.path) || graph.path.IsEmpty() ||
        !ReadString(Member(item, "role"), role)) {
        return context.CorruptRow(Row::Graphs, GraphsPlace);
    }

    const usize found = FindName(RoleNames, role);
    if (found >= sizeof(RoleNames) / sizeof(RoleNames[0])) {
        return context.CorruptRow(Row::Graphs, graph.path);
    }

    graph.role = static_cast<ExchangeRigGraphRole>(found);
    graph.firstNode = static_cast<uint32>(nodes_.Size());
    graph.firstLink = static_cast<uint32>(links_.Size());
    NodeMap byName(*allocator_);
    if (auto read = context.ForEach(Member(item, "nodes"), Row::Graphs, graph.path,
                                    [&](JsonValue node, usize) noexcept -> Result<void> {
                                        return ReadNode(node, byName, context);
                                    });
        !read) {
        return read;
    }

    if (auto read = context.ForEach(Member(item, "links"), Row::Graphs, graph.path,
                                    [&](JsonValue link, usize) noexcept -> Result<void> {
                                        return ReadLink(link, byName, context);
                                    });
        !read) {
        return read;
    }

    graph.nodeCount = static_cast<uint32>(nodes_.Size()) - graph.firstNode;
    graph.linkCount = static_cast<uint32>(links_.Size()) - graph.firstLink;
    return graphs_.TryPushBack(graph);
}

Result<void> ExchangeRigGraphSource::ReadNode(JsonValue item, NodeMap& byName,
                                              ExchangeRigContext& context) noexcept {
    using namespace exchange_rig_graph_source;

    ExchangeRigSourceNode node;
    node.json = item;
    node.graph = static_cast<uint32>(graphs_.Size());
    StringView kind;
    if (!ReadString(Member(item, "name"), node.name) || node.name.IsEmpty() ||
        !ReadString(Member(item, "kind"), kind) || !OptString(Member(item, "type"), node.type) ||
        !ReadPosition(Member(item, "position"), node.position) || nodes_.Size() >= MaxNodes) {
        return context.CorruptRow(Row::Graphs, node.name.IsEmpty() ? GraphsPlace : node.name);
    }

    // 모르는 종류는 나중 판의 UE가 더한 것이다. 옮기지 못한 노드가 된다.
    node.kind = static_cast<ExchangeRigNodeKind>(FindName(KindNames, kind));
    auto added = byName.Insert(node.name, static_cast<uint32>(nodes_.Size()));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value() == InsertOutcome::AlreadyPresent) {
        return context.CorruptRow(Row::Graphs, node.name);
    }

    node.firstPin = static_cast<uint32>(pins_.Size());
    if (auto read = context.ForEach(Member(item, "pins"), Row::Graphs, node.name,
                                    [&](JsonValue pin, usize) noexcept -> Result<void> {
                                        return ReadPin(pin, node, context);
                                    });
        !read) {
        return read;
    }

    node.pinCount = static_cast<uint32>(pins_.Size()) - node.firstPin;
    return nodes_.TryPushBack(node);
}

Result<void> ExchangeRigGraphSource::ReadPin(JsonValue item, const ExchangeRigSourceNode& node,
                                             ExchangeRigContext& context) noexcept {
    using namespace exchange_rig_graph_source;

    ExchangeRigSourcePin pin;
    pin.json = item;
    StringView direction;
    if (!ReadString(Member(item, "name"), pin.name) || pin.name.IsEmpty() ||
        !ReadString(Member(item, "direction"), direction) ||
        !OptBool(Member(item, "isExecute"), pin.isExecute) ||
        !OptBool(Member(item, "isWildcard"), pin.isWildcard) || pins_.Size() >= MaxPins) {
        return context.CorruptRow(Row::Graphs, node.name);
    }

    const usize found = FindName(DirectionNames, direction);
    if (found >= sizeof(DirectionNames) / sizeof(DirectionNames[0])) {
        return context.CorruptRow(Row::Graphs, node.name);
    }

    pin.direction = static_cast<ExchangeRigPinDirection>(found);
    return pins_.TryPushBack(pin);
}

bool ExchangeRigGraphSource::FindPlace(StringView text, const NodeMap& byName,
                                       ExchangeRigPinPlace& out) const noexcept {
    StringView name;
    StringView rest;
    if (!text.Split(".", name, rest)) {
        return false;
    }

    const uint32* const found = byName.Find(name);
    if (found == nullptr) {
        return false;
    }

    out.node = *found;
    StringView pinName = rest;
    StringView path;
    if (!rest.Split(".", pinName, path)) {
        pinName = rest;
        path = StringView();
    }

    const ExchangeRigSourcePin* const pin = FindPin(nodes_[out.node], pinName);
    if (pin == nullptr) {
        return false;
    }

    out.pin = static_cast<uint32>(pin - pins_.Data());
    out.path = path;
    return true;
}

Result<void> ExchangeRigGraphSource::ReadLink(JsonValue item, const NodeMap& byName,
                                              ExchangeRigContext& context) noexcept {
    using namespace exchange_rig_graph_source;

    StringView from;
    StringView to;
    ExchangeRigSourceLink link;
    if (!item.IsValid() || !OptArray(item) || item.Size() != 2 || !ReadString(item.At(0), from) ||
        !ReadString(item.At(1), to) || !FindPlace(from, byName, link.from) ||
        !FindPlace(to, byName, link.to) || links_.Size() >= MaxLinks) {
        return context.CorruptRow(Row::Graphs, to.IsEmpty() ? GraphsPlace : to);
    }

    return links_.TryPushBack(link);
}

Result<void> ExchangeRigGraphSource::IndexLinks() noexcept {
    using namespace exchange_rig_graph_source;

    if (auto reserved = linksByTarget_.TryEnsureCapacity(links_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < links_.Size(); ++index) {
        if (auto added = linksByTarget_.TryPushBack(index); !added) {
            return added;
        }
    }

    algo::Sort(linksByTarget_.View(), [&](uint32 left, uint32 right) noexcept {
        const ExchangeRigPinPlace& a = links_[left].to;
        const ExchangeRigPinPlace& b = links_[right].to;
        return ComesBefore(a, b) || (!ComesBefore(b, a) && left < right);
    });
    return Result<void>::Success();
}

Span<const uint32> ExchangeRigGraphSource::LinksInto(uint32 pin) const noexcept {
    // 받는 핀이 before보다 앞인 연결의 수다.
    const auto countBefore = [&](uint32 before) noexcept {
        usize low = 0;
        usize high = linksByTarget_.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (links_[linksByTarget_[middle]].to.pin < before) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low;
    };
    const usize first = countBefore(pin);
    return linksByTarget_.View().Slice(first, countBefore(pin + 1) - first);
}

Span<const uint32> ExchangeRigGraphSource::LinksFrom(uint32 pin, StringView path) const noexcept {
    const Span<const uint32> links = LinksInto(pin);
    usize low = 0;
    usize high = links.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (StringView::CompareBytes(links_[links[middle]].to.path, path) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return links.Slice(low, links.Size() - low);
}

const ExchangeRigSourcePin* ExchangeRigGraphSource::FindPin(const ExchangeRigSourceNode& node,
                                                            StringView name) const noexcept {
    for (const ExchangeRigSourcePin& pin : PinsOf(node)) {
        if (pin.name.ByteCount() == name.ByteCount() &&
            pin.name.StartsWith(name, StringComparison::IgnoreAsciiCase)) {
            return &pin;
        }
    }

    return nullptr;
}

bool ExchangeRigGraphSource::HasNode(Span<const StringView> types) const noexcept {
    for (const ExchangeRigSourceNode& node : nodes_) {
        const StringView name = ExchangeRigTypeName(node);
        for (const StringView type : types) {
            if (name == type) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks::exchange_detail
