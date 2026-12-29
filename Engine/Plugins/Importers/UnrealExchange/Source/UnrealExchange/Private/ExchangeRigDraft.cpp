#include "ExchangeRigDraft.h"

#include <ContentHashing/ContentHasher.h>
#include <ControlRigTools/ControlRigNodeFactory.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeContentGuid.h"

namespace rocks::exchange_detail {

namespace exchange_rig_draft {

constexpr StringView NodeRole = "graph:rig-node";

// 주인의 자리에서 둘째부터의 노드를 놓는 간격이다. 끼운 노드는 주인의 왼쪽에 세로로 늘어선다.
constexpr float ColumnOffset = -240.0f;
constexpr float RowHeight = 96.0f;

// 이름 하나를 읽는다. 문서의 이름은 catalog의 pool에 있다.
Result<NameLease> Text(const ControlRigCatalog& catalog, Name name) noexcept {
    return catalog.Names().Acquire(name);
}

} // namespace exchange_rig_draft

Result<uint32> ExchangeRigDraft::Add(StringView key, Span<const uint8> properties) noexcept {
    using Added = Result<uint32>;
    const StringView parts[] = {asset_, exchange_rig_draft::NodeRole, owner_.graph, owner_.name,
                                key};
    auto count = counts_.FindOrAdd(HashGuid<ContentHasher>(parts), uint32{0});
    if (!count) {
        return Added::Failure(count.Error());
    }

    StringBuilder<16> number(allocator_);
    if (auto written = number.TryAppendFormat("{}", (*count.Value().value)++); !written) {
        return Added::Failure(written.Error());
    }

    const StringView numbered[] = {
        asset_, exchange_rig_draft::NodeRole, owner_.graph, owner_.name, key, number.View()};
    const Guid id = HashGuid<ContentHasher>(numbered);
    auto node = MakeControlRigNode(catalog_, key, id, properties, allocator_);
    if (!node) {
        return Added::Failure(node.Error());
    }

    auto order = orders_.FindOrAdd(owner_.node, uint32{0});
    if (!order) {
        return Added::Failure(order.Error());
    }

    const Info info{owner_, (*order.Value().value)++};

    const uint32 index = static_cast<uint32>(nodes_.Size());
    if (auto inserted = byId_.Insert(id, index); !inserted) {
        return Added::Failure(inserted.Error());
    }

    if (auto kept = infos_.TryPushBack(info); !kept) {
        return Added::Failure(kept.Error());
    }

    auto kept = nodes_.TryPushBack(Move(node.Value()));
    return kept ? Added::Success(uint32(index)) : Added::Failure(kept.Error());
}

Result<ExchangeRigPort> ExchangeRigDraft::Port(uint32 node, StringView pin) const noexcept {
    const auto name = catalog_.Names().TryIntern(pin);
    return name ? Result<ExchangeRigPort>::Success(ExchangeRigPort{node, name.Value()})
                : Result<ExchangeRigPort>::Failure(name.Error());
}

Result<ExchangeRigPort> ExchangeRigDraft::Part(const ExchangeRigPort& port,
                                               StringView part) const noexcept {
    const auto base = exchange_rig_draft::Text(catalog_, port.pin);
    if (!base) {
        return Result<ExchangeRigPort>::Failure(base.Error());
    }

    StringBuilder<64> path(allocator_);
    if (auto written = path.TryAppendFormat("{}.{}", base.Value().View(), part); !written) {
        return Result<ExchangeRigPort>::Failure(written.Error());
    }

    return Port(port.node, path.View());
}

Result<void> ExchangeRigDraft::Connect(uint32 from, StringView fromPin, uint32 to,
                                       StringView toPin) noexcept {
    const auto source = Port(from, fromPin);
    const auto target = Port(to, toPin);
    return source && target ? Connect(source.Value(), target.Value())
                            : Result<void>::Failure(source ? target.Error() : source.Error());
}

Result<void> ExchangeRigDraft::SetValue(const ExchangeRigPort& port,
                                        const ControlRigValue& value) noexcept {
    if (value.numbers.IsEmpty() && value.names.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<NameLease> leases(allocator_);
    Array<StringView> names(allocator_);
    for (const Name name : value.names) {
        // 빈 이름은 글이 없다.
        if (name.IsNone()) {
            if (auto added = names.TryPushBack(StringView()); !added) {
                return added;
            }

            continue;
        }

        auto lease = exchange_rig_draft::Text(catalog_, name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = names.TryPushBack(lease.Value().View()); !added) {
            return added;
        }

        if (auto kept = leases.TryPushBack(Move(lease.Value())); !kept) {
            return kept;
        }
    }

    const auto record = WriteControlRigValueRecord(value.numbers.View(), names.View(), allocator_);
    return record ? AddControlRigPinValue(nodes_[port.node], port.pin, record.Value().View())
                  : Result<void>::Failure(record.Error());
}

Result<Span<const ControlRigNodePin>> ExchangeRigDraft::PinsOf(uint32 node) const noexcept {
    using Pins = Result<Span<const ControlRigNodePin>>;
    if (pinsNode_ != node) {
        pinsNode_ = ExchangeRigNone;
        if (auto collected = catalog_.CollectPins(nodes_[node], allocator_, pins_); !collected) {
            return Pins::Failure(collected.Error());
        }

        pinsNode_ = node;
    }

    return Pins::Success(pins_.View());
}

Result<nodegraph::PinTypeId> ExchangeRigDraft::PinType(const ExchangeRigPort& port) const noexcept {
    using Type = Result<nodegraph::PinTypeId>;
    const auto pins = PinsOf(port.node);
    const auto text = exchange_rig_draft::Text(catalog_, port.pin);
    if (!pins || !text) {
        return Type::Failure(pins ? text.Error() : pins.Error());
    }

    ControlRigPinPath path;
    if (!FindControlRigPin(pins.Value(), text.Value().View(), path)) {
        return Type::Success(nodegraph::PinTypeId(nodegraph::UnresolvedPinType));
    }

    const ControlRigNodePin& pin = pins.Value()[path.pin];
    if (path.component == RigValueComponent::Whole) {
        return Type::Success(nodegraph::PinTypeId(pin.type));
    }

    RigComponentLayout layout;
    (void)FindRigValueComponent(pin.pin.type, path.component, layout);
    return Type::Success(RigPinTypeOf(layout.type, false));
}

uint32 ExchangeRigDraft::FindEdge(const ExchangeRigPort& port, bool isOutput) const noexcept {
    for (uint32 index = 0; index < edges_.Size(); ++index) {
        const ExchangeRigPort& end = isOutput ? edges_[index].from : edges_[index].to;
        if (end.node == port.node && end.pin == port.pin) {
            return index;
        }
    }

    return ExchangeRigNone;
}

Result<void> ExchangeRigDraft::Write(nodegraph::Graph& graph,
                                     nodegraph::GraphLayout& layout) const noexcept {
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const nodegraph::GraphNode& source = nodes_[index];
        nodegraph::GraphNode node(graph.nodes.GetAllocator());
        node.id = source.id;
        node.type = source.type;
        node.typeSchemaVersion = source.typeSchemaVersion;
        if (auto copied = node.properties.bytes.TryAppend(source.properties.bytes.View());
            !copied) {
            return copied;
        }

        for (const nodegraph::PinValueEntry& value : source.inputDefaults) {
            if (auto copied = AddControlRigPinValue(node, value.pin, value.value.bytes.View());
                !copied) {
                return copied;
            }
        }

        if (auto added = graph.nodes.TryPushBack(Move(node)); !added) {
            return added;
        }

        const Info& info = infos_[index];
        nodegraph::NodeLayout placed(layout.nodes.GetAllocator());
        placed.node = source.id;
        placed.position = info.owner.position;
        if (info.order != 0) {
            placed.position.x += exchange_rig_draft::ColumnOffset;
            placed.position.y += exchange_rig_draft::RowHeight * static_cast<float>(info.order - 1);
        }

        if (auto added = layout.nodes.TryPushBack(Move(placed)); !added) {
            return added;
        }
    }

    for (const ExchangeRigDraftEdge& edge : edges_) {
        nodegraph::GraphEdge made;
        made.fromNode = nodes_[edge.from.node].id;
        made.fromPin = edge.from.pin;
        made.toNode = nodes_[edge.to.node].id;
        made.toPin = edge.to.pin;
        if (auto added = graph.edges.TryPushBack(made); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
