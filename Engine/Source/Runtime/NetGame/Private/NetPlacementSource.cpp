#include "NetPlacementSource.h"

#include "NetDeclared.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/NameField.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {

namespace {

// 값이 같은 것을 기준으로 하는지다. 아니면 앞의 값을 이어 쓸 수 없다.
bool SharesFrame(const NetPlacement& left, const NetPlacement& right) noexcept {
    return left.mode == right.mode && left.target == right.target &&
           left.parent.Handle() == right.parent.Handle() &&
           left.part.Handle() == right.part.Handle() && left.declared == right.declared &&
           left.socket == right.socket;
}

} // namespace

NetAttachment NetPlacementSource::Find(NetObjectId object, ObjectHandle component) const noexcept {
    const ObjectHandle owner = world_.GetOwningActor(component);
    const NetObjectId parent = replication_.Find(owner);
    // 딸린 것은 만든 뒤로 두 쪽이 저마다 움직이므로 딸린 것만 거기에 붙는다(6.59절).
    if (parent.IsNull() || !replication_.IsSeenWith(object, parent) ||
        (replication_.IsCompanion(parent) && !replication_.IsCompanion(object))) {
        return NetAttachment{.parent = owner};
    }

    return FindIn(parent, component);
}

NetAttachment NetPlacementSource::FindOwn(NetObjectId object,
                                          ObjectHandle component) const noexcept {
    return FindIn(object, component);
}

NetAttachment NetPlacementSource::FindIn(NetObjectId parent,
                                         ObjectHandle component) const noexcept {
    NetAttachment result;
    result.parent = world_.GetOwningActor(component);
    // component를 바로 가리키는 것이 먼저다. 부모가 루트를 바꿔도 뜻이 같다.
    for (const NetObjectPart& part : replication_.Parts(parent)) {
        if (part.object == component) {
            result.found = true;
            result.target = NetPlacementTarget::Part;
            return result;
        }
    }

    const uint32 declared = FindDeclared(world_, result.parent, component);
    if (declared != NetComponentState::NotDeclared) {
        result.found = true;
        result.target = NetPlacementTarget::Declared;
        result.declared = static_cast<uint16>(declared);
        return result;
    }

    auto root = world_.With<Actor>(result.parent,
                                   [](Actor& value) noexcept { return value.RootComponent(); });
    result.found = root && root.Value() == component;
    result.unnamed = !result.found;
    return result;
}

bool NetPlacementSource::IsStillAttached(NetObjectId object, const SceneComponent& scene,
                                         const NetPlacement& placement) const noexcept {
    const ObjectHandle parent = scene.Parent();
    const ObjectHandle owner = world_.GetOwningActor(parent);
    if (parent.IsNull() || placement.parent.Handle() != owner) {
        return false;
    }

    const NetAttachment now =
        owner == scene.GetOwner() ? FindOwn(object, parent) : Find(object, parent);
    const bool isPart = now.found && now.target == NetPlacementTarget::Part;
    if ((!now.found && !now.unnamed) || isPart != (placement.target == NetPlacementTarget::Part) ||
        (isPart && placement.part.Handle() != parent)) {
        return false;
    }

    if (placement.target == NetPlacementTarget::Root) {
        auto root =
            world_.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root || root.Value() != parent) {
            return false;
        }
    }

    const auto socket = NameOf(scene.AttachSocketName());
    return !socket || socket.Value() == placement.socket;
}

Result<Name> NetPlacementSource::NameOf(StringView socket) const noexcept {
    if (socket.IsEmpty()) {
        return Result<Name>::Success(Name{});
    }

    // NamePool은 보낼 수 없는 이름도 받는다.
    if (auto valid = ValidateNameFieldText(socket, NetAllocator()); !valid) {
        return Result<Name>::Failure(valid.Error());
    }

    NamePool* names = world_.Objects().Names();
    return names != nullptr ? names->TryIntern(socket)
                            : Result<Name>::Failure(ErrorCode::Unsupported);
}

TypeId NetPlacementSource::TypeOf(ObjectHandle object) const noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), object);
    return type ? type.Value().Id() : TypeId{};
}

Result<NetComponentValues> NetPlacementSource::ReadValues(World& world,
                                                          ObjectHandle component) noexcept {
    using Read = Result<NetComponentValues>;
    NetComponentValues values;
    auto enabled = world.With<Component>(
        component, [](Component& value) noexcept { return value.IsEnabled(); });
    if (!enabled) {
        return Read::Failure(enabled.Error());
    }

    values.shown.enabled = enabled.Value();
    auto scene = world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        values.shown.visible = value.GetVisibleFlag();
        values.shown.hiddenInGame = value.IsHiddenInGame();
        values.parent = value.Parent();
        values.attached = value.AttachedTransform();
        values.absolute = AbsoluteFlags(value);
        values.follows = value.ReplicatesTransform();
    });
    if (!scene && scene.Error() != ErrorCode::TypeMismatch) {
        return Read::Failure(scene.Error());
    }

    values.scene = static_cast<bool>(scene);
    auto welded = world.With<PrimitiveComponent>(
        component, [](PrimitiveComponent& body) noexcept { return body.IsWelded(); });
    values.welded = welded && welded.Value();
    return Read::Success(values);
}

bool NetPlacementSource::Repair(NetPlacement& next, const NetPlacement& current) noexcept {
    const bool shares = SharesFrame(current, next);
    const bool moved = !next.location.IsFinite();
    const bool turned = !next.rotation.IsFinite() || !next.rotation.TryNormalize();
    const bool scaled = !next.scale.IsFinite();
    if (moved) {
        next.location = shares ? current.location : Vec3d();
    }

    if (turned) {
        next.rotation = shares ? current.rotation : Quatd::Identity();
    }

    if (scaled) {
        next.scale = shares ? current.scale : Vec3d::One();
    }

    return moved || turned || scaled;
}

void NetPlacementSource::Attach(NetPlacement& next, const NetAttachment& attachment,
                                ObjectHandle component, Name socket) noexcept {
    next.mode = NetPlacementMode::Attached;
    next.target = attachment.target;
    next.parent = WeakObjectRef<Actor>(attachment.parent);
    next.part = attachment.target == NetPlacementTarget::Part
                    ? WeakObjectRef<SceneComponent>(component)
                    : WeakObjectRef<SceneComponent>();
    next.declared = attachment.declared;
    next.socket = socket;
}

void NetPlacementSource::Clear(NetPlacement& next) noexcept {
    next.ClearParent();
    next.mode = NetPlacementMode::None;
    next.absolute = 0;
    SetTransform(next, Transform::Identity());
}

void NetPlacementSource::SetTransform(NetPlacement& next, const Transform& transform) noexcept {
    next.location = transform.translation;
    next.rotation = transform.rotation;
    next.scale = transform.scale;
}

uint8 NetPlacementSource::AbsoluteFlags(const SceneComponent& component) noexcept {
    return static_cast<uint8>(
        (component.IsAbsoluteLocation() ? NetPlacement::AbsoluteLocation : 0) |
        (component.IsAbsoluteRotation() ? NetPlacement::AbsoluteRotation : 0) |
        (component.IsAbsoluteScale() ? NetPlacement::AbsoluteScale : 0));
}

} // namespace rocks::net
