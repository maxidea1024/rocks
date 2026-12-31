#include "TextureGraphInterface.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <TextureGraph/TextureGraphCall.generated.h>
#include <TextureGraph/TextureGraphCall.h>
#include <TextureGraphTools/TextureGraphCatalog.h>

// `Texture` 도메인의 등록이다(Docs/Design/TextureGraph.ko.md 4.2절).
namespace rocks::texturegraph {

namespace {

// 핀의 키를 keys에 넣고 서술을 out 끝에 더한다.
Result<void> AddTexturePins(Span<const TextureNodePin> pins, bool input, NamePool& names,
                            Name* keys, Array<nodegraph::PinDescriptor>& out) noexcept {
    for (usize at = 0; at < pins.Size(); ++at) {
        const TextureNodePin& pin = pins[at];
        auto key = names.TryIntern(pin.key);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        keys[at] = key.Value();
        const auto type = static_cast<nodegraph::PinTypeId>(pin.type);
        if (auto added =
                out.TryPushBack(input ? nodegraph::InputPin(key.Value(), type, pin.displayName)
                                      : nodegraph::OutputPin(key.Value(), type, pin.displayName));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

TextureGraphCatalog::TextureGraphCatalog(Allocator& allocator) noexcept
    : schema_(*this, allocator), entries_(allocator) {
}

TextureGraphCatalog::~TextureGraphCatalog() noexcept {
    ROCKS_ASSERT(!registered_ && !schemaRegistered_);
}

Result<void> TextureGraphCatalog::Register(nodegraph::NodeTypeRegistry& registry,
                                           ModuleLease lease) noexcept {
    if (registered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto domain = registry.Names().TryIntern(TextureGraphDomainName);
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    domain_ = domain.Value();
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

Result<void> TextureGraphCatalog::RegisterTypes(nodegraph::NodeTypeRegistry& registry,
                                                ModuleLease lease) noexcept {
    NamePool& names = registry.Names();
    const Span<const TextureNodeType> types = TextureNodeTypes();
    if (auto reserved = entries_.TryReserve(types.Size()); !reserved) {
        return reserved;
    }

    Array<nodegraph::PinDescriptor> pins(entries_.GetAllocator());
    for (const TextureNodeType& type : types) {
        auto name = names.TryIntern(type.type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        Entry entry{};
        entry.type = name.Value();
        entry.node = &type;
        pins.Clear();
        if (auto added = AddTexturePins(type.inputs, true, names, entry.inputs, pins); !added) {
            return added;
        }

        if (auto added = AddTexturePins(type.outputs, false, names, entry.outputs, pins); !added) {
            return added;
        }

        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = entry.type;
        descriptor.schemaVersion = TextureNodeVersion;
        descriptor.staticPins = pins.View();
        descriptor.menu = {.displayName = type.displayName,
                           .category = type.category,
                           .keywords = type.keywords,
                           .tooltip = type.tooltip};
        // 그림을 만드는 노드는 결과를 바로 보인다.
        descriptor.bodyExpanded = !IsTextureValueNode(type.op) && HasTextureImage(type.op);
        if (type.op == TextureNodeOp::Graph) {
            descriptor.propertiesStruct = GeneratedType<TextureGraphCallProperties>::Id();
            descriptor.dynamicPins = &CollectTextureGraphCallPins;
        }

        auto registered = registry.RegisterNodeType(domain_, descriptor, lease);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        entry.id = registered.Value();
        if (auto added = entries_.TryPushBack(entry); !added) {
            (void)registry.UnregisterNodeType(entry.id);
            return added;
        }

        if (type.op == TextureNodeOp::Output) {
            outputType_ = entry.type;
        }
    }

    return Result<void>::Success();
}

void TextureGraphCatalog::Rollback(nodegraph::NodeTypeRegistry& registry) noexcept {
    while (!entries_.IsEmpty()) {
        (void)registry.UnregisterNodeType(entries_.Last().id);
        (void)entries_.TryPopBack();
    }

    if (schemaRegistered_) {
        (void)registry.UnregisterSchema(schemaId_);
        schemaRegistered_ = false;
    }

    outputType_ = Name();
}

Result<void> TextureGraphCatalog::Unregister(nodegraph::NodeTypeRegistry& registry) noexcept {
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
    outputType_ = Name();
    return Result<void>::Success();
}

const TextureGraphCatalog::Entry* TextureGraphCatalog::FindEntry(Name type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

const TextureNodeType* TextureGraphCatalog::Find(Name type) const noexcept {
    const Entry* entry = FindEntry(type);
    return entry != nullptr ? entry->node : nullptr;
}

Name TextureGraphCatalog::InputKey(Name type, usize index) const noexcept {
    const Entry* entry = FindEntry(type);
    return entry != nullptr && index < entry->node->inputs.Size() ? entry->inputs[index] : Name();
}

const TextureNodePin* TextureGraphCatalog::FindInput(Name type, Name key) const noexcept {
    const Entry* entry = FindEntry(type);
    if (entry == nullptr) {
        return nullptr;
    }

    for (usize at = 0; at < entry->node->inputs.Size(); ++at) {
        if (entry->inputs[at] == key) {
            return &entry->node->inputs[at];
        }
    }

    return nullptr;
}

usize TextureGraphCatalog::FindOutputIndex(Name type, Name key) const noexcept {
    const Entry* entry = FindEntry(type);
    if (entry == nullptr) {
        return IndexNone;
    }

    for (usize at = 0; at < entry->node->outputs.Size(); ++at) {
        if (entry->outputs[at] == key) {
            return at;
        }
    }

    return IndexNone;
}

} // namespace rocks::texturegraph
