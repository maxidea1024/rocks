#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Assert.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

namespace {

struct AnimationConversion {
    AnimationPinType from;
    AnimationPinType to;
    StringView key;
};

// 핀을 이을 때 저절로 넣는 변환이다(13.4절).
constexpr AnimationConversion AnimationConversions[] = {
    {AnimationPinType::Bool, AnimationPinType::Int, "Animation.Convert.BoolToInt"},
    {AnimationPinType::Bool, AnimationPinType::Float, "Animation.Convert.BoolToFloat"},
    {AnimationPinType::Int, AnimationPinType::Float, "Animation.Convert.IntToFloat"},
};

// 그래프와 함께 생기고 그래프마다 하나인 노드다. 지우거나 복사할 수 없고 메뉴에 나오지 않는다.
constexpr bool IsBuiltWithGraph(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::Output || kind == AnimationNodeKind::StateEntry ||
           kind == AnimationNodeKind::ConditionOutput;
}

nodegraph::NodeCapabilities CapabilitiesOf(AnimationNodeKind kind) noexcept {
    if (IsBuiltWithGraph(kind)) {
        return nodegraph::NodeCapabilities::None;
    }

    return kind == AnimationNodeKind::StateTransition
               ? nodegraph::DefaultNodeCapabilities | nodegraph::NodeCapabilities::RequiresBothEnds
               : nodegraph::DefaultNodeCapabilities;
}

Result<nodegraph::PinDescriptor> ToDocumentPin(const AnimationNodePin& pin, AnimationNodeKind kind,
                                               NamePool& names) noexcept {
    using Converted = Result<nodegraph::PinDescriptor>;
    auto key = names.TryIntern(pin.key);
    if (!key) {
        return Converted::Failure(key.Error());
    }

    const StringView displayName = pin.displayName.IsEmpty() ? pin.key : pin.displayName;
    const auto type = static_cast<nodegraph::PinTypeId>(pin.type);
    nodegraph::PinDescriptor out = pin.input ? nodegraph::InputPin(key.Value(), type, displayName)
                                             : nodegraph::OutputPin(key.Value(), type, displayName);
    out.advanced = pin.advanced;
    const bool structural = IsAnimationStructuralPin(pin.type);
    if (structural) {
        out.kind = nodegraph::PinKind::Structural;
        // 전이의 출발은 하나이고, 상태에는 전이가 여럿 들어온다.
        if (pin.input && kind != AnimationNodeKind::StateTransition) {
            out.maxEdges = nodegraph::UnlimitedEdges;
        }
    }

    if (structural || pin.type == AnimationPinType::Pose) {
        out.valuePolicy = nodegraph::PinValuePolicy::Hidden;
    }

    return Converted::Success(out);
}

// 속성에 따라 달라지는 핀이다. context는 실행 서술이다.
Result<void> CollectDynamicPins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept {
    const auto& type = *static_cast<const AnimationNodeType*>(input.context);
    SystemAllocator scratch;
    AnimationNodePinList pins(scratch);
    if (auto collected =
            CollectAnimationNodePins(type, input.node.properties.bytes.View(), scratch, pins);
        !collected) {
        return Result<void>::Failure(collected.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    // 앞의 고정 핀은 서술의 staticPins에 이미 있다.
    for (usize index = type.pins.Size(); index < pins.View().Size(); ++index) {
        auto pin = ToDocumentPin(pins.View()[index], type.kind, input.names);
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        if (auto added = out.Add(pin.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

AnimationGraphCatalog::~AnimationGraphCatalog() noexcept {
    ROCKS_ASSERT(!schemaRegistered_ && entries_.IsEmpty());
}

Result<void> AnimationGraphCatalog::Register(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (schemaRegistered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto domain = registry.Names().TryIntern(AnimationGraphDomainName);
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
    schemaRegistered_ = true;
    if (auto added = AddMissing(registry); !added) {
        (void)Unregister(registry);
        return added;
    }

    revision_ = nodes_.Revision();
    return Result<void>::Success();
}

Result<void> AnimationGraphCatalog::Sync(nodegraph::NodeTypeRegistry& registry) noexcept {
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

Result<void> AnimationGraphCatalog::Unregister(nodegraph::NodeTypeRegistry& registry) noexcept {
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
    domain_ = Name();
    return Result<void>::Success();
}

Result<void> AnimationGraphCatalog::AddMissing(nodegraph::NodeTypeRegistry& registry) noexcept {
    for (const RegisteredAnimationNode& node : nodes_.Nodes()) {
        bool found = false;
        for (const UniquePtr<Entry>& entry : entries_) {
            found = found || entry->node.id == node.id;
        }

        if (found) {
            continue;
        }

        if (auto added = Add(registry, node); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCatalog::Add(nodegraph::NodeTypeRegistry& registry,
                                        const RegisteredAnimationNode& node) noexcept {
    NamePool& names = registry.Names();
    auto name = names.TryIntern(node.type.key);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto entry = UniquePtr<Entry>::TryMake(allocator_, Entry{name.Value(), node, {}});
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    // 등록한 뒤에 실패하지 않게 자리를 먼저 만든다.
    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return reserved;
    }

    const AnimationNodeType& type = entry.Value()->node.type;
    Array<nodegraph::PinDescriptor> pins(allocator_);
    for (const AnimationNodePin& pin : type.pins) {
        auto converted = ToDocumentPin(pin, type.kind, names);
        if (!converted) {
            return Result<void>::Failure(converted.Error());
        }

        if (auto pushed = pins.TryPushBack(converted.Value()); !pushed) {
            return pushed;
        }
    }

    nodegraph::NodeTypeDescriptor descriptor;
    descriptor.type = name.Value();
    descriptor.schemaVersion = type.version;
    descriptor.propertiesStruct = type.properties != nullptr ? type.properties().id : Guid{};
    descriptor.staticPins = pins.View();
    if (type.describePins != nullptr) {
        descriptor.dynamicPins = &CollectDynamicPins;
        descriptor.dynamicPinsContext = &type;
    }

    // 메뉴 이름이 비어 있으면 메뉴에 나오지 않는다. 제목은 schema의 DescribeNodeTitle이 준다.
    if (!IsBuiltWithGraph(type.kind)) {
        descriptor.menu.displayName = type.displayName;
    }

    descriptor.menu.category = type.category;
    descriptor.menu.tooltip = type.tooltip;
    descriptor.capabilities = CapabilitiesOf(type.kind);
    descriptor.ownedGraphs = type.ownedGraphs;
    descriptor.migrate = type.migrate;
    auto registered = registry.RegisterNodeType(domain_, descriptor, node.lease);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    entry.Value()->id = registered.Value();
    return entries_.TryPushBack(Move(entry.Value()));
}

Result<void> AnimationGraphCatalog::Remove(nodegraph::NodeTypeRegistry& registry,
                                           bool staleOnly) noexcept {
    for (usize index = entries_.Size(); index-- > 0;) {
        const Entry& entry = *entries_[index];
        bool registered = false;
        if (staleOnly) {
            for (const RegisteredAnimationNode& node : nodes_.Nodes()) {
                registered = registered || node.id == entry.node.id;
            }
        }

        if (registered) {
            continue;
        }

        auto removed = registry.UnregisterNodeType(entry.id);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            return removed;
        }

        if (auto erased = entries_.TryRemoveAt(index); !erased) {
            return erased;
        }
    }

    return Result<void>::Success();
}

const AnimationNodeType* AnimationGraphCatalog::Find(Name type) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->type == type) {
            return &entry->node.type;
        }
    }

    return nullptr;
}

Name AnimationGraphCatalog::FindName(StringView key) const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->node.type.key == key) {
            return entry->type;
        }
    }

    return Name();
}

Name AnimationGraphCatalog::ConversionType(AnimationPinType from,
                                           AnimationPinType to) const noexcept {
    for (const AnimationConversion& conversion : AnimationConversions) {
        if (conversion.from == from && conversion.to == to) {
            return FindName(conversion.key);
        }
    }

    return Name();
}

} // namespace rocks
