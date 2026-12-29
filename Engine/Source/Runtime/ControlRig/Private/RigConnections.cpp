#include <ControlRig/RigConnections.h>
#include <ControlRig/RigHierarchy.h>

namespace rocks {

RigConnections::RigConnections(Allocator& allocator) noexcept
    : connections_(allocator), targets_(allocator) {
}

Result<void> RigConnections::Add(Name connector, Span<const RigElementKey> targets,
                                 bool isAfterConstruction) noexcept {
    if (!connector.IsValid() || connector.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RigElementKey& target : targets) {
        if (!target.name.IsValid() || target.name.IsNone() ||
            target.kind == RigElementKind::Connector) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (FindConnection(connector) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const usize first = targets_.Size();
    if (auto reserved = targets_.TryEnsureCapacity(first + targets.Size()); !reserved) {
        return reserved;
    }

    const Connection added{connector, static_cast<uint32>(first),
                           static_cast<uint32>(targets.Size()), isAfterConstruction};
    if (auto pushed = connections_.TryPushBack(added); !pushed) {
        return pushed;
    }

    for (const RigElementKey& target : targets) {
        (void)targets_.TryPushBack(RigElementRef{.key = target, .scope = RigHierarchy::NoModule});
    }

    return Result<void>::Success();
}

void RigConnections::Clear() noexcept {
    connections_.Clear();
    targets_.Clear();
}

void RigConnections::Refresh(const RigHierarchy& hierarchy) noexcept {
    for (RigElementRef& target : targets_) {
        target.lastFound = hierarchy.Find(target.key);
    }
}

const RigConnections::Connection* RigConnections::FindConnection(Name connector) const noexcept {
    for (const Connection& connection : connections_) {
        if (connection.connector == connector) {
            return &connection;
        }
    }

    return nullptr;
}

bool RigConnections::IsWaiting(Name connector) const noexcept {
    const Connection* const found = isConstructed_ ? nullptr : FindConnection(connector);
    return found != nullptr && found->isAfterConstruction;
}

Span<const RigElementRef> RigConnections::Targets(Name connector) const noexcept {
    const Connection* const found = FindConnection(connector);
    return found == nullptr || (found->isAfterConstruction && !isConstructed_)
               ? Span<const RigElementRef>()
               : targets_.View().Slice(found->first, found->count);
}

uint32 RigConnections::Find(const RigHierarchy& hierarchy, Name connector) const noexcept {
    const Span<const RigElementRef> targets = Targets(connector);
    if (targets.Size() != 1) {
        return RigHierarchy::NoElement;
    }

    const RigElementRef& target = targets[0];
    return hierarchy.IsKnownAs(target.lastFound, RigHierarchy::NoModule, target.key)
               ? target.lastFound
               : hierarchy.Find(target.key);
}

Result<void> RigConnections::CopyFrom(const RigConnections& source) noexcept {
    if (this == &source) {
        return Result<void>::Success();
    }

    Clear();
    isConstructed_ = source.isConstructed_;
    if (auto copied = targets_.TryAppend(source.targets_.View()); !copied) {
        return copied;
    }

    auto copied = connections_.TryAppend(source.connections_.View());
    if (!copied) {
        Clear();
    }

    return copied;
}

} // namespace rocks
