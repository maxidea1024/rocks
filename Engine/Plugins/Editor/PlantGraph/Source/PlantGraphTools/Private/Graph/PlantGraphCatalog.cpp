#include <Core/Assert.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <PlantGraphTools/Graph/PlantGraphCatalog.h>

// `Plant` 도메인의 등록이다(Docs/Design/Foliage 15.4절).
namespace rocks::plant {

PlantGraphCatalog::PlantGraphCatalog(Allocator& allocator) noexcept
    : schema_(*this, allocator), entries_(allocator) {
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
    if (auto types = RegisterTypes(registry, Move(lease)); !types) {
        Rollback(registry);
        return types;
    }

    registered_ = true;
    return Result<void>::Success();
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
        for (const PlantNodePin& pin : type.inputs) {
            auto key = names.TryIntern(pin.key);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            entry.inputs[pinCount] = key.Value();
            nodegraph::PinDescriptor& described = pins[pinCount++];
            described = nodegraph::InputPin(key.Value(),
                                            static_cast<nodegraph::PinTypeId>(pin.type), pin.key);
            described.maxEdges = pin.allowsMany ? nodegraph::UnlimitedEdges : uint16{1};
            described.advanced = pin.isAdvanced;
        }

        pins[pinCount++] = nodegraph::OutputPin(
            output_, static_cast<nodegraph::PinTypeId>(type.output), PlantNodeOutputPin);

        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = entry.type;
        descriptor.schemaVersion = PlantNodeVersion;
        descriptor.propertiesStruct = type.settings().id;
        descriptor.staticPins = Span<const nodegraph::PinDescriptor>(pins, pinCount);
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

void PlantGraphCatalog::Rollback(nodegraph::NodeTypeRegistry& registry) noexcept {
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

Name PlantGraphCatalog::TypeName(StringView type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.node->type == type) {
            return entry.type;
        }
    }

    return Name();
}

Name PlantGraphCatalog::InputKey(Name type, usize index) const noexcept {
    const Entry* const entry = FindEntry(type);
    return entry != nullptr && index < entry->node->inputs.Size() ? entry->inputs[index] : Name();
}

} // namespace rocks::plant
