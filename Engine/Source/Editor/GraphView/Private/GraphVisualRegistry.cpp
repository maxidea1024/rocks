#include <Core/Math/MathUtility.h>
#include <GraphView/GraphVisualRegistry.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

namespace {

// 타입 색 테이블이 잘못됐으면 참이다: 같은 타입이 두 번(어느 색인지 모호하다)이거나
// UnresolvedPinType(타입 모름·끌기 미리보기의 "입력 없음" 표시 값 — 개정 39)이 있다.
bool GraphVisualsInvalidTypeTable(Span<const GraphPinTypeColor> colors) noexcept {
    for (usize index = 0; index < colors.Size(); ++index) {
        if (colors[index].type == nodegraph::UnresolvedPinType) {
            return true;
        }

        for (usize other = index + 1; other < colors.Size(); ++other) {
            if (colors[index].type == colors[other].type) {
                return true;
            }
        }
    }

    return false;
}

// 타입 색 테이블에서 type 색을 찾는다(없으면 nullptr).
const LinearColor* GraphVisualsFindTypeColor(Span<const GraphPinTypeColor> colors,
                                             nodegraph::PinTypeId type) noexcept {
    for (const GraphPinTypeColor& typed : colors) {
        if (typed.type == type) {
            return &typed.color;
        }
    }

    return nullptr;
}

} // namespace

GraphVisualRegistry::GraphVisualRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), domains_(allocator) {
}

Result<void> GraphVisualRegistry::RegisterDomain(const GraphDomainVisuals& visuals) noexcept {
    const float fraction = visuals.hoverDeemphasisDarkFraction;
    if (visuals.domain == Name() || !math::IsFinite(fraction) || fraction < 0.0f ||
        fraction > 1.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GraphVisualsInvalidTypeTable(visuals.wireTypeColors) ||
        GraphVisualsInvalidTypeTable(visuals.unconnectedPinTypeColors)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(visuals.domain) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    DomainEntry entry(allocator_);
    if (auto copied = entry.pinColors.TryAppend(visuals.pinTypeColors); !copied) {
        return copied;
    }

    if (auto copied = entry.wireColors.TryAppend(visuals.wireTypeColors); !copied) {
        return copied;
    }

    if (auto copied = entry.unconnectedColors.TryAppend(visuals.unconnectedPinTypeColors);
        !copied) {
        return copied;
    }

    entry.visuals = visuals;
    if (auto pushed = domains_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    // 테이블은 자기 복사본을 가리킨다(이동 뒤 자리에서 다시 잇는다).
    DomainEntry& stored = domains_[domains_.Size() - 1];
    stored.visuals.pinTypeColors = stored.pinColors.View();
    stored.visuals.wireTypeColors = stored.wireColors.View();
    stored.visuals.unconnectedPinTypeColors = stored.unconnectedColors.View();
    return Result<void>::Success();
}

Result<void> GraphVisualRegistry::SetNodeTitleColor(Name domain, Name type,
                                                    LinearColor color) noexcept {
    if (type == Name()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (DomainEntry& entry : domains_) {
        if (entry.visuals.domain == domain) {
            auto stored = entry.titleColors.InsertOrAssign(type, color);
            return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> GraphVisualRegistry::SetNodeShape(Name domain, Name type,
                                               const GraphNodeShape& shape) noexcept {
    if (type == Name() || !math::IsFinite(shape.cornerRadius) || shape.cornerRadius < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    DomainEntry* entry = FindMutable(domain);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto stored = entry->shapes.InsertOrAssign(type, shape);
    return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
}

Result<void> GraphVisualRegistry::SetPinColor(Name domain, Name type, nodegraph::PinKey pinKey,
                                              LinearColor color,
                                              GraphPinColorState state) noexcept {
    if (type == Name() || pinKey == Name()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    DomainEntry* entry = FindMutable(domain);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto stored = entry->pinKeyColors.InsertOrAssign(PinColorKey{type, pinKey, state}, color);
    return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
}

Result<void> GraphVisualRegistry::SetNodePinTypeColor(Name domain, Name type,
                                                      nodegraph::PinTypeId pinType,
                                                      LinearColor color) noexcept {
    if (type == Name()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    DomainEntry* entry = FindMutable(domain);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto stored = entry->nodePinTypeColors.InsertOrAssign(NodePinTypeKey{type, pinType}, color);
    return stored ? Result<void>::Success() : Result<void>::Failure(stored.Error());
}

LinearColor GraphVisualRegistry::PinColor(Name domain, Name type, nodegraph::PinKey pinKey,
                                          nodegraph::PinKind kind, nodegraph::PinTypeId pinType,
                                          bool connected) const noexcept {
    const DomainEntry* entry = Find(domain);
    if (entry == nullptr) {
        return PinColor(domain, kind, pinType);
    }

    const GraphPinColorState current =
        connected ? GraphPinColorState::Connected : GraphPinColorState::Unconnected;
    const GraphPinColorState states[] = {current, GraphPinColorState::Always};
    for (const GraphPinColorState state : states) {
        if (const LinearColor* color = entry->pinKeyColors.Find(PinColorKey{type, pinKey, state});
            color != nullptr) {
            return *color;
        }
    }

    if (const LinearColor* color = entry->nodePinTypeColors.Find(NodePinTypeKey{type, pinType});
        color != nullptr) {
        return *color;
    }

    if (!connected && kind == nodegraph::PinKind::Data) {
        if (const LinearColor* color =
                GraphVisualsFindTypeColor(entry->unconnectedColors.View(), pinType);
            color != nullptr) {
            return *color;
        }
    }

    return PinColor(domain, kind, pinType);
}

LinearColor GraphVisualRegistry::PinColor(Name domain, nodegraph::PinKind kind,
                                          nodegraph::PinTypeId type) const noexcept {
    const DomainEntry* entry = Find(domain);
    if (kind == nodegraph::PinKind::Flow) {
        return entry != nullptr ? entry->visuals.flowPinColor : GraphFlowPinColor;
    }

    if (type == nodegraph::UnresolvedPinType) {
        return entry != nullptr ? entry->visuals.wildcardPinColor : GraphWildcardPinColor;
    }

    if (entry == nullptr) {
        return GraphDefaultPinColor;
    }

    return type < entry->pinColors.Size() ? entry->pinColors[type] : entry->visuals.defaultPinColor;
}

LinearColor GraphVisualRegistry::DefaultPinColor(Name domain) const noexcept {
    const DomainEntry* entry = Find(domain);
    return entry != nullptr ? entry->visuals.defaultPinColor : GraphDefaultPinColor;
}

LinearColor GraphVisualRegistry::NodeTitleColor(Name domain, Name type) const noexcept {
    const DomainEntry* entry = Find(domain);
    if (entry == nullptr) {
        return GraphDefaultNodeTitleColor;
    }

    const LinearColor* color = entry->titleColors.Find(type);
    return color != nullptr ? *color : entry->visuals.nodeTitleColor;
}

GraphNodeShape GraphVisualRegistry::NodeShape(Name domain, Name type) const noexcept {
    const DomainEntry* entry = Find(domain);
    const GraphNodeShape* shape = entry != nullptr ? entry->shapes.Find(type) : nullptr;
    return shape != nullptr ? *shape : GraphNodeShape{};
}

LinearColor GraphVisualRegistry::WireColor(Name domain, nodegraph::PinKind kind,
                                           nodegraph::PinTypeId outputType,
                                           nodegraph::PinTypeId inputType) const noexcept {
    const DomainEntry* entry = Find(domain);
    if (entry != nullptr && entry->visuals.wireColorMode == GraphWireColorMode::Fixed) {
        // 출력 쪽 타입이 앞선다(UE DetermineWiringStyle — 출력 핀 또는 입력 핀이 Substrate).
        const nodegraph::PinTypeId ends[] = {outputType, inputType};
        for (const nodegraph::PinTypeId type : ends) {
            if (const LinearColor* color =
                    GraphVisualsFindTypeColor(entry->wireColors.View(), type);
                color != nullptr) {
                return *color;
            }
        }

        return entry->visuals.wireColor;
    }

    return PinColor(domain, kind, outputType);
}

float GraphVisualRegistry::HoverDeemphasisDarkFraction(Name domain) const noexcept {
    const DomainEntry* entry = Find(domain);
    return entry != nullptr ? entry->visuals.hoverDeemphasisDarkFraction
                            : GraphDefaultHoverDeemphasisDarkFraction;
}

GraphVisualRegistry::DomainEntry* GraphVisualRegistry::FindMutable(Name domain) noexcept {
    for (DomainEntry& entry : domains_) {
        if (entry.visuals.domain == domain) {
            return &entry;
        }
    }

    return nullptr;
}

const GraphVisualRegistry::DomainEntry* GraphVisualRegistry::Find(Name domain) const noexcept {
    for (const DomainEntry& entry : domains_) {
        if (entry.visuals.domain == domain) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
