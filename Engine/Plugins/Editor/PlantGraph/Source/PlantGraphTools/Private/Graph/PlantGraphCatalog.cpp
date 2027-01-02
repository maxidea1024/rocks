#include "../Subgraph/PlantSubgraphRegistration.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Memory/SystemAllocator.h>
#include <PlantGraphTools/Graph/PlantGraphCatalog.h>

// `Plant` 도메인의 등록이다(Docs/Design/Foliage 15.4절).
namespace rocks::plant {

namespace {

Result<nodegraph::PinDescriptor> DescribeInput(const PlantNodePin& pin, NamePool& names) noexcept {
    using Described = Result<nodegraph::PinDescriptor>;
    auto key = names.TryIntern(pin.key);
    if (!key) {
        return Described::Failure(key.Error());
    }

    nodegraph::PinDescriptor described =
        nodegraph::InputPin(key.Value(), static_cast<nodegraph::PinTypeId>(pin.type), pin.key);
    described.maxEdges = pin.allowsMany ? nodegraph::UnlimitedEdges : uint16{1};
    described.advanced = pin.isAdvanced;
    return Described::Success(described);
}

// 설정에 따라 열린 입력 핀이다. context는 PlantNodeType이다.
Result<void> CollectOpenInputs(const nodegraph::DynamicPinsInput& input,
                               nodegraph::PinList& out) noexcept {
    const auto& type = *static_cast<const PlantNodeType*>(input.context);
    SystemAllocator scratch;
    auto open = type.openInputs(scratch, input.node.properties.bytes.View());
    if (!open) {
        return Result<void>::Failure(open.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    for (usize at = 0; at < type.inputs.Size(); ++at) {
        if ((open.Value() >> at & 1) == 0) {
            continue;
        }

        auto described = DescribeInput(type.inputs[at], input.names);
        if (!described) {
            return Result<void>::Failure(described.Error());
        }

        if (auto added = out.Add(described.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

PlantGraphCatalog::PlantGraphCatalog(Allocator& allocator) noexcept
    : schema_(*this, allocator), entries_(allocator), subgraphEntries_(allocator) {
}

PlantGraphCatalog::~PlantGraphCatalog() noexcept {
    ROCKS_ASSERT(!registered_ && !schemaRegistered_);
}

Result<void> PlantGraphCatalog::Register(nodegraph::NodeTypeRegistry& registry,
                                         ModuleLease lease) noexcept {
    if (registered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto domain = registry.Names().TryIntern(PlantGraphDomainName);
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    auto output = registry.Names().TryIntern(PlantNodeOutputPin);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    domain_ = domain.Value();
    output_ = output.Value();
    auto schema = registry.RegisterSchema(schema_, lease);
    if (!schema) {
        domain_ = Name();
        return Result<void>::Failure(schema.Error());
    }

    schemaId_ = schema.Value();
    schemaRegistered_ = true;
    auto types = RegisterSubgraphTypes(registry, lease);
    if (types) {
        types = RegisterTypes(registry, Move(lease));
    }

    if (!types) {
        Rollback(registry);
        return types;
    }

    registered_ = true;
    return Result<void>::Success();
}

Result<uint32> PlantGraphCatalog::OpenInputs(Allocator& allocator,
                                             const nodegraph::GraphNode& node) const noexcept {
    const PlantNodeType* const type = Find(node.type);
    if (type == nullptr || type->openInputs == nullptr) {
        return Result<uint32>::Success(NumericLimits<uint32>::Max());
    }

    auto open = type->openInputs(allocator, node.properties.bytes.View());
    if (open) {
        return Result<uint32>::Success(open.Value());
    }

    return open.Error() == ErrorCode::OutOfMemory ? Result<uint32>::Failure(ErrorCode::OutOfMemory)
                                                  : Result<uint32>::Success(0);
}

Result<void> PlantGraphCatalog::RegisterTypes(nodegraph::NodeTypeRegistry& registry,
                                              ModuleLease lease) noexcept {
    NamePool& names = registry.Names();
    const Span<const PlantNodeType> types = PlantNodeTypes();
    if (auto reserved = entries_.TryReserve(types.Size()); !reserved) {
        return reserved;
    }

    for (const PlantNodeType& type : types) {
        ROCKS_ASSERT(type.inputs.Size() <= MaxInputs);
        auto name = names.TryIntern(type.type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        Entry entry{};
        entry.type = name.Value();
        entry.node = &type;
        nodegraph::PinDescriptor pins[MaxInputs + 1];
        usize pinCount = 0;
        for (usize at = 0; at < type.inputs.Size(); ++at) {
            auto described = DescribeInput(type.inputs[at], names);
            if (!described) {
                return Result<void>::Failure(described.Error());
            }

            entry.inputs[at] = described.Value().key;
            if (type.openInputs == nullptr) {
                pins[pinCount++] = described.Value();
            }
        }

        if (type.hasOutput) {
            pins[pinCount++] = nodegraph::OutputPin(
                output_, static_cast<nodegraph::PinTypeId>(type.output), PlantNodeOutputPin);
        }

        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = entry.type;
        descriptor.schemaVersion = PlantNodeVersion;
        descriptor.propertiesStruct = type.settings().id;
        descriptor.staticPins = Span<const nodegraph::PinDescriptor>(pins, pinCount);
        if (type.openInputs != nullptr) {
            descriptor.dynamicPins = &CollectOpenInputs;
            descriptor.dynamicPinsContext = &type;
        }

        descriptor.menu = {.displayName = type.displayName,
                           .category = type.category,
                           .keywords = type.keywords,
                           .tooltip = type.tooltip};
        auto registered = registry.RegisterNodeType(domain_, descriptor, lease);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        entry.id = registered.Value();
        if (auto added = entries_.TryPushBack(entry); !added) {
            (void)registry.UnregisterNodeType(entry.id);
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantGraphCatalog::RegisterSubgraphTypes(nodegraph::NodeTypeRegistry& registry,
                                                      const ModuleLease& lease) noexcept {
    for (const PlantSubgraphNodeInfo& info : PlantSubgraphNodes()) {
        auto name = registry.Names().TryIntern(info.type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = name.Value();
        descriptor.schemaVersion = PlantNodeVersion;
        descriptor.propertiesStruct = info.settings().id;
        descriptor.dynamicPins = info.pins;
        descriptor.menu = info.menu;
        auto registered = registry.RegisterNodeType(domain_, descriptor, lease);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        if (auto added =
                subgraphEntries_.TryPushBack({name.Value(), &info.settings(), registered.Value()});
            !added) {
            (void)registry.UnregisterNodeType(registered.Value());
            return added;
        }
    }

    return Result<void>::Success();
}

void PlantGraphCatalog::Rollback(nodegraph::NodeTypeRegistry& registry) noexcept {
    while (!subgraphEntries_.IsEmpty()) {
        (void)registry.UnregisterNodeType(subgraphEntries_.Last().id);
        (void)subgraphEntries_.TryPopBack();
    }

    while (!entries_.IsEmpty()) {
        (void)registry.UnregisterNodeType(entries_.Last().id);
        (void)entries_.TryPopBack();
    }

    if (schemaRegistered_) {
        (void)registry.UnregisterSchema(schemaId_);
        schemaRegistered_ = false;
    }
}

Result<void> PlantGraphCatalog::Unregister(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (!registered_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    while (!entries_.IsEmpty()) {
        auto removed = registry.UnregisterNodeType(entries_.Last().id);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            return removed;
        }

        (void)entries_.TryPopBack();
    }

    while (!subgraphEntries_.IsEmpty()) {
        auto removed = registry.UnregisterNodeType(subgraphEntries_.Last().id);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            return removed;
        }

        (void)subgraphEntries_.TryPopBack();
    }

    auto schema = registry.UnregisterSchema(schemaId_);
    if (!schema && schema.Error() != ErrorCode::NotFound) {
        return schema;
    }

    schemaRegistered_ = false;
    registered_ = false;
    return Result<void>::Success();
}

const PlantGraphCatalog::Entry* PlantGraphCatalog::FindEntry(Name type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

const PlantNodeType* PlantGraphCatalog::Find(Name type) const noexcept {
    const Entry* const entry = FindEntry(type);
    return entry != nullptr ? entry->node : nullptr;
}

const TypeSchema* PlantGraphCatalog::SettingsOf(Name type) const noexcept {
    if (const PlantNodeType* const node = Find(type); node != nullptr) {
        return &node->settings();
    }

    for (const SubgraphEntry& entry : subgraphEntries_) {
        if (entry.type == type) {
            return entry.settings;
        }
    }

    return nullptr;
}

Name PlantGraphCatalog::TypeName(StringView type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.node->type == type) {
            return entry.type;
        }
    }

    const Span<const PlantSubgraphNodeInfo> others = PlantSubgraphNodes();
    for (usize at = 0; at < subgraphEntries_.Size(); ++at) {
        if (others[at].type == type) {
            return subgraphEntries_[at].type;
        }
    }

    return Name();
}

Name PlantGraphCatalog::InputKey(Name type, usize index) const noexcept {
    const Entry* const entry = FindEntry(type);
    return entry != nullptr && index < entry->node->inputs.Size() ? entry->inputs[index] : Name();
}

} // namespace rocks::plant
