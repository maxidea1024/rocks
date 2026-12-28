#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <Core/Assert.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

namespace {

// 노드가 갖는 핀을 모은다. propertyBytes가 비어 있으면 속성은 모두 기본값이다.
Result<void> CollectNodePins(const ControlRigCatalogNode& type, Span<const uint8> propertyBytes,
                             Allocator& scratch, ControlRigNodePinList& out) noexcept {
    out.Clear();
    if (type.flow == nullptr) {
        RigNodePinList& source = out.Source();
        if (auto collected = CollectRigNodePins(type.node.type, propertyBytes, scratch, source);
            !collected) {
            return collected;
        }

        for (const RigNodePin& pin : source.View()) {
            if (auto added = out.Add(pin); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    for (const RigNodePin& pin : type.flow->pins) {
        if (auto added = out.Add(pin); !added) {
            return added;
        }
    }

    if (type.flow->describePins == nullptr) {
        return Result<void>::Success();
    }

    auto properties = OpenRigNodeProperties(type.flow->properties(), propertyBytes, scratch);
    return properties ? type.flow->describePins(properties.Value(), out)
                      : Result<void>::Failure(properties.Error());
}

bool HasDynamicPins(const ControlRigCatalogNode& type) noexcept {
    return type.flow != nullptr ? type.flow->describePins != nullptr
                                : type.node.type.describePins != nullptr;
}

Span<const RigNodePin> FixedPins(const ControlRigCatalogNode& type) noexcept {
    return type.flow != nullptr ? type.flow->pins : type.node.type.pins;
}

// 속성에 따라 달라지는 핀이다. context는 ControlRigCatalogNode다.
Result<void> CollectDynamicPins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept {
    const auto& type = *static_cast<const ControlRigCatalogNode*>(input.context);
    SystemAllocator scratch;
    ControlRigNodePinList pins(scratch, *type.pinTypes);
    if (auto collected = CollectNodePins(type, input.node.properties.bytes.View(), scratch, pins);
        !collected) {
        return Result<void>::Failure(collected.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    // 앞의 고정 핀은 서술의 staticPins에 이미 있다.
    for (usize index = FixedPins(type).Size(); index < pins.View().Size(); ++index) {
        if (auto added = AddControlRigDocumentPins(pins.View()[index], input.names, true, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

ControlRigCatalog::~ControlRigCatalog() noexcept {
    ROCKS_ASSERT(!schemaRegistered_ && entries_.IsEmpty());
}

Result<void> ControlRigCatalog::Register(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (schemaRegistered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto domain = registry.Names().TryIntern(ControlRigDomainName);
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    domain_ = domain.Value();
    auto schema = registry.RegisterSchema(schema_, ModuleLease());
    if (!schema) {
        domain_ = Name();
        return Result<void>::Failure(schema.Error());
    }

    schemaId_ = schema.Value();
    names_ = &registry.Names();
    schemaRegistered_ = true;
    if (auto added = AddMissing(registry); !added) {
        (void)Unregister(registry);
        return added;
    }

    revision_ = nodes_.Revision();
    return Result<void>::Success();
}

Result<void> ControlRigCatalog::Sync(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (!schemaRegistered_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsCurrent()) {
        return Result<void>::Success();
    }

    // 같은 키를 다른 모듈이 다시 등록했을 수 있어 없어진 것을 먼저 뺀다.
    if (auto removed = Remove(registry, true); !removed) {
        return removed;
    }

    if (auto added = AddMissing(registry); !added) {
        return added;
    }

    revision_ = nodes_.Revision();
    return Result<void>::Success();
}

Result<void> ControlRigCatalog::Unregister(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (!schemaRegistered_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto removed = Remove(registry, false); !removed) {
        return removed;
    }

    auto schema = registry.UnregisterSchema(schemaId_);
    if (!schema && schema.Error() != ErrorCode::NotFound) {
        return schema;
    }

    schemaRegistered_ = false;
    names_ = nullptr;
    domain_ = Name();
    return Result<void>::Success();
}

NamePool& ControlRigCatalog::Names() const noexcept {
    ROCKS_ASSERT(names_ != nullptr);
    return *names_;
}

Result<void> ControlRigCatalog::AddMissing(nodegraph::NodeTypeRegistry& registry) noexcept {
    const auto isAdded = [this](const ControlRigFlowNodeType* flow, uint64 id) noexcept {
        for (const UniquePtr<ControlRigCatalogNode>& entry : entries_) {
            if (entry->flow == flow && entry->node.id == id) {
                return true;
            }
        }

        return false;
    };
    for (const ControlRigFlowNodeType& flow : ControlRigFlowNodes()) {
        if (isAdded(&flow, 0)) {
            continue;
        }

        ControlRigCatalogNode node;
        node.flow = &flow;
        if (auto added = Add(registry, node); !added) {
            return added;
        }
    }

    for (const RegisteredRigNode& registered : nodes_.Nodes()) {
        if (isAdded(nullptr, registered.id)) {
            continue;
        }

        ControlRigCatalogNode node;
        node.node = registered;
        if (auto added = Add(registry, node); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCatalog::AddEnums(Span<const RigNodePin> pins) noexcept {
    for (const RigNodePin& pin : pins) {
        if (pin.enumType == nullptr) {
            continue;
        }

        if (auto added = pinTypes_.AddEnum(pin.enumType()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCatalog::Add(nodegraph::NodeTypeRegistry& registry,
                                    const ControlRigCatalogNode& node) noexcept {
    NamePool& names = registry.Names();
    auto name = names.TryIntern(node.Key());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto made = UniquePtr<ControlRigCatalogNode>::TryMake(allocator_, node);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 등록한 뒤에 실패하지 않게 자리를 먼저 만든다.
    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return reserved;
    }

    ControlRigCatalogNode& entry = *made.Value();
    entry.type = name.Value();
    entry.pinTypes = &pinTypes_;
    // 속성에서 나오는 핀의 열거형은 기본 속성의 것만 안다.
    ControlRigNodePinList pins(allocator_, pinTypes_);
    if (entry.flow == nullptr) {
        if (auto collected =
                CollectRigNodePins(entry.node.type, Span<const uint8>(), allocator_, pins.Source());
            !collected) {
            return collected;
        }

        if (auto added = AddEnums(pins.Source().View()); !added) {
            return added;
        }
    }

    nodegraph::PinList documentPins(allocator_);
    for (const RigNodePin& pin : FixedPins(entry)) {
        pins.Clear();
        if (auto added = pins.Add(pin); !added) {
            return added;
        }

        if (auto added = AddControlRigDocumentPins(pins.View()[0], names, false, documentPins);
            !added) {
            return added;
        }
    }

    const RigPropertiesSchemaFn properties = entry.Properties();
    nodegraph::NodeTypeDescriptor descriptor;
    descriptor.type = entry.type;
    descriptor.schemaVersion = entry.Version();
    descriptor.propertiesStruct = properties != nullptr ? properties().id : Guid{};
    descriptor.staticPins = documentPins.View();
    if (HasDynamicPins(entry)) {
        descriptor.dynamicPins = &CollectDynamicPins;
        descriptor.dynamicPinsContext = &entry;
    }

    // 메뉴 이름이 비어 있으면 메뉴에 나오지 않는다. 제목은 schema가 준다. 부르는 노드는 함수마다의
    // 항목으로 나온다(16.8절).
    if (entry.flow == nullptr || (!IsBuiltWithControlRigFunction(entry.flow->kind) &&
                                  entry.flow->kind != ControlRigFlowKind::CallFunction)) {
        descriptor.menu.displayName = entry.DisplayName();
    }

    if (entry.flow != nullptr) {
        descriptor.menu.category = entry.flow->category;
        descriptor.menu.keywords = entry.flow->keywords;
        descriptor.menu.tooltip = entry.flow->tooltip;
        if (entry.flow->isSinglePerDocument) {
            descriptor.capabilities =
                descriptor.capabilities | nodegraph::NodeCapabilities::SinglePerDocument;
        }

        if (IsBuiltWithControlRigFunction(entry.flow->kind)) {
            descriptor.capabilities = nodegraph::NodeCapabilities::None;
        }
    } else {
        descriptor.menu.category = entry.node.type.category;
        descriptor.menu.keywords = entry.node.type.keywords;
        descriptor.menu.tooltip = entry.node.type.tooltip;
        descriptor.migrate = entry.node.type.migrate;
    }

    auto registered = registry.RegisterNodeType(domain_, descriptor, entry.node.lease);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    entry.registration = registered.Value();
    return entries_.TryPushBack(Move(made.Value()));
}

Result<void> ControlRigCatalog::Remove(nodegraph::NodeTypeRegistry& registry,
                                       bool staleOnly) noexcept {
    for (usize index = entries_.Size(); index-- > 0;) {
        const ControlRigCatalogNode& entry = *entries_[index];
        bool isKept = staleOnly && entry.flow != nullptr;
        if (staleOnly) {
            for (const RegisteredRigNode& node : nodes_.Nodes()) {
                isKept = isKept || node.id == entry.node.id;
            }
        }

        if (isKept) {
            continue;
        }

        auto removed = registry.UnregisterNodeType(entry.registration);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            return removed;
        }

        if (auto erased = entries_.TryRemoveAt(index); !erased) {
            return erased;
        }
    }

    return Result<void>::Success();
}

const ControlRigCatalogNode* ControlRigCatalog::Find(Name type) const noexcept {
    for (const UniquePtr<ControlRigCatalogNode>& entry : entries_) {
        if (entry->type == type) {
            return entry.Get();
        }
    }

    return nullptr;
}

Name ControlRigCatalog::FindName(StringView key) const noexcept {
    for (const UniquePtr<ControlRigCatalogNode>& entry : entries_) {
        if (entry->Key() == key) {
            return entry->type;
        }
    }

    return Name();
}

Result<void> ControlRigCatalog::CollectPins(const nodegraph::GraphNode& node, Allocator& scratch,
                                            ControlRigNodePinList& out) const noexcept {
    const ControlRigCatalogNode* type = Find(node.type);
    if (type == nullptr) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto collected = CollectNodePins(*type, node.properties.bytes.View(), scratch, out);
        !collected) {
        return Result<void>::Failure(collected.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
