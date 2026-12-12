#include <Core/Math/MathUtility.h>
#include <GraphView/GraphVisualRegistry.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

GraphVisualRegistry::GraphVisualRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), domains_(allocator) {
}

Result<void> GraphVisualRegistry::RegisterDomain(const GraphDomainVisuals& visuals) noexcept {
    const float fraction = visuals.hoverDeemphasisDarkFraction;
    if (visuals.domain == Name() || !math::IsFinite(fraction) || fraction < 0.0f ||
        fraction > 1.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(visuals.domain) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    DomainEntry entry(allocator_);
    if (auto copied = entry.pinColors.TryAppend(visuals.pinTypeColors); !copied) {
        return copied;
    }

    entry.visuals = visuals;
    if (auto pushed = domains_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    // 표는 자기 복사본을 가리킨다(이동 뒤 자리에서 다시 잇는다).
    DomainEntry& stored = domains_[domains_.Size() - 1];
    stored.visuals.pinTypeColors = stored.pinColors.View();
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

LinearColor GraphVisualRegistry::WireColor(Name domain, nodegraph::PinKind kind,
                                           nodegraph::PinTypeId type) const noexcept {
    const DomainEntry* entry = Find(domain);
    if (entry != nullptr && entry->visuals.wireColorMode == GraphWireColorMode::Fixed) {
        return entry->visuals.wireColor;
    }

    return PinColor(domain, kind, type);
}

float GraphVisualRegistry::HoverDeemphasisDarkFraction(Name domain) const noexcept {
    const DomainEntry* entry = Find(domain);
    return entry != nullptr ? entry->visuals.hoverDeemphasisDarkFraction
                            : GraphDefaultHoverDeemphasisDarkFraction;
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
