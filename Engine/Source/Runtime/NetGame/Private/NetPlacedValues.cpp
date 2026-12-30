#include "NetPlacedValues.h"

#include "NetComponentWriter.h"
#include "NetDeclared.h"
#include "NetReplicatedTypes.h"

#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetServerReplication.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {

NetPlacedValues::NetPlacedValues() noexcept : components_(NetAllocator()), fields_(NetAllocator()) {
}

Result<void> NetPlacedValues::TryKeep(World& world, NetReplicatedTypes& types, ObjectHandle actor,
                                      Span<const PlacedNetPart> saved) noexcept {
    actor_ = actor;
    Array<ObjectHandle> components(NetAllocator());
    auto read = world.With<Actor>(actor, [&](Actor& value) noexcept {
        root_ = value.RootComponent();
        follows_ = value.Replication().replicateTransform;
        return components.TryAppend(value.Components());
    });
    if (!read) {
        return read;
    }

    const auto keepFields = [&](ObjectHandle object) noexcept {
        NetKeptValues values;
        auto kept = values.TryKeep(world.Objects(), world.Access(), types.Schemas(), object);
        if (!kept) {
            return kept;
        }

        return fields_.TryPushBack(Move(values));
    };
    if (auto kept = keepFields(actor); !kept) {
        return kept;
    }

    for (const PlacedNetPart& part : saved) {
        if (part.ownFields && types.Contains(part.type)) {
            if (auto kept = keepFields(part.component); !kept) {
                return kept;
            }
        }
    }

    for (const ObjectHandle component : components) {
        bool ownFields = false;
        for (const PlacedNetPart& part : saved) {
            ownFields = ownFields || (part.component == component && part.ownFields &&
                                      types.Contains(part.type));
        }

        if (auto kept = KeepComponent(world, component, ownFields); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> NetPlacedValues::KeepComponent(World& world, ObjectHandle component,
                                            bool ownFields) noexcept {
    auto replicated = world.With<Component>(
        component, [](Component& value) noexcept { return value.IsReplicated(); });
    if (!replicated) {
        return Result<void>::Failure(replicated.Error());
    }

    if (!replicated.Value() && !ownFields && component != root_) {
        return Result<void>::Success(); // 보내는 것이 없다
    }

    auto values = NetPlacementSource::ReadValues(world, component);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    KeptComponent kept(NetAllocator());
    kept.component = component;
    kept.values = values.Value();
    kept.replicated = replicated.Value();
    kept.ownFields = ownFields;
    if (kept.values.scene) {
        auto socket = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            return kept.socket.TryAssign(scene.AttachSocketName());
        });
        if (!socket) {
            return socket;
        }
    }

    return components_.TryPushBack(Move(kept));
}

const NetPlacedValues::KeptComponent* NetPlacedValues::Find(ObjectHandle component) const noexcept {
    for (const KeptComponent& kept : components_) {
        if (kept.component == component) {
            return &kept;
        }
    }

    return nullptr;
}

NetPlacedJudgement NetPlacedValues::Judge(World& world, NetReplicatedTypes& types,
                                          const NetServerReplication& replication,
                                          const NetComponentWriter& components,
                                          NetObjectId object) const noexcept {
    const Span<const NetObjectPart> parts = replication.Parts(object);
    if (parts.Size() < 2 || parts[0].object != actor_) {
        return NetPlacedJudgement{.touch = NetTouch::NotJudged};
    }

    if (linked_) {
        return NetPlacedJudgement{.touch = NetTouch::Linked};
    }

    // 더하지 못했거나 게임이 뺀 것이다. 자기 필드로 가는, 자리가 없는 component만 상태 객체가 없다.
    for (const KeptComponent& kept : components_) {
        const bool sent = kept.replicated || kept.ownFields;
        if (sent && (kept.values.scene || !kept.ownFields) && !components.Has(kept.component)) {
            return NetPlacedJudgement{.touch = NetTouch::Structure};
        }
    }

    if (const NetTouch touch = JudgeActor(world, parts[1].object); touch != NetTouch::None) {
        return NetPlacedJudgement{.touch = touch};
    }

    for (usize number = 0; number < parts.Size(); ++number) {
        const NetObjectPart& part = parts[number];
        if (number == 1) {
            continue; // NetTransform이다. JudgeActor가 보았다
        }

        if (part.serial == 0) {
            const NetKeptValues* values = nullptr;
            for (const NetKeptValues& kept : fields_) {
                values = kept.Object() == part.object ? &kept : values;
            }

            if (part.object.IsNull() || values == nullptr) {
                return NetPlacedJudgement{.touch = NetTouch::Structure};
            }

            const NetKeptValues::Change change =
                values->FindChange(world.Objects(), world.Access(), types.Schemas(), &replication);
            if (change.found) {
                return NetPlacedJudgement{.touch = change.outOfMemory ? NetTouch::Memory
                                                                      : NetTouch::Value,
                                          .part = static_cast<uint32>(number),
                                          .field = change.field};
            }

            continue;
        }

        // 엔진이 붙이는 상태 객체만 실행 중에 더한 것으로 치지 않는다.
        NetPlacement placement;
        auto target =
            world.With<NetComponentState>(part.object, [&](NetComponentState& state) noexcept {
                placement = state.Placement();
                return state.Target();
            });
        const KeptComponent* kept = target ? Find(target.Value()) : nullptr;
        const NetTouch touch =
            kept != nullptr ? JudgeComponent(world, *kept, placement) : NetTouch::Structure;
        if (touch != NetTouch::None) {
            return NetPlacedJudgement{.touch = touch, .part = static_cast<uint32>(number)};
        }
    }

    return NetPlacedJudgement{};
}

void NetPlacedValues::VisitLocalChanges(World& world, NetReplicatedTypes& types,
                                        void (*visit)(void* user,
                                                      const NetPlacedChange& change) noexcept,
                                        void* user) const noexcept {
    for (const NetKeptValues& kept : fields_) {
        for (uint32 first = 0;;) {
            const NetKeptValues::Change change =
                kept.FindChange(world.Objects(), world.Access(), types.Schemas(), nullptr, first);
            // 필드를 모르면 객체가 없어졌거나 타입을 다시 등록한 것이다.
            if (!change.found || change.field == NetKeptValues::AnyField) {
                break;
            }

            // 다른 셀이 이쪽에 늦게 올라와 World가 채운 참조는 이쪽이 바꾼 값이 아니다.
            if (!change.outOfMemory &&
                !world.IsFilledByEntityLink(
                    kept.Object(),
                    kept.SourceField(world.Objects(), world.Access(), change.field))) {
                visit(user, NetPlacedChange{.touch = NetTouch::Value,
                                            .object = kept.Object(),
                                            .field = change.field,
                                            .fieldName = kept.FieldName(change.field)});
            }

            first = change.field + 1;
        }
    }

    const auto root =
        world.With<Actor>(actor_, [](Actor& value) noexcept { return value.RootComponent(); });
    if (root && root.Value() != root_ && follows_) {
        visit(user, NetPlacedChange{.touch = NetTouch::Place, .object = actor_});
    }

    for (const KeptComponent& kept : components_) {
        const auto now = NetPlacementSource::ReadValues(world, kept.component);
        if (!now) {
            continue;
        }

        const NetComponentValues& values = now.Value();
        const bool sent = kept.replicated || kept.ownFields;
        NetComponentShown shown = values.shown;
        if (kept.ownFields) {
            shown.enabled = kept.values.shown.enabled; // 자기 필드로 이미 견주었다
        }

        if (sent && shown != kept.values.shown) {
            visit(user, NetPlacedChange{.touch = NetTouch::Component, .object = kept.component});
        }

        // 자리를 복제하지 않는 것은 이쪽이 움직여도 된다.
        const bool placed = kept.component == root_ ? follows_ : sent && kept.values.follows;
        if (!kept.values.scene || !placed) {
            continue;
        }

        const auto sameSocket =
            world.With<SceneComponent>(kept.component, [&](SceneComponent& scene) noexcept {
                return scene.AttachSocketName() == kept.socket.View();
            });
        const bool same = (!sameSocket || sameSocket.Value()) &&
                          values.parent == kept.values.parent &&
                          values.absolute == kept.values.absolute &&
                          values.attached.translation == kept.values.attached.translation &&
                          values.attached.rotation == kept.values.attached.rotation &&
                          values.attached.scale == kept.values.attached.scale;
        if (!same) {
            visit(user, NetPlacedChange{.touch = NetTouch::Place, .object = kept.component});
        }
    }
}

NetTouch NetPlacedValues::JudgeActor(World& world, ObjectHandle transform) const noexcept {
    struct Now {
        ObjectHandle root{};
        bool follows = false;
    };
    auto now = world.With<Actor>(actor_, [](Actor& value) noexcept {
        return Now{.root = value.RootComponent(),
                   .follows = value.Replication().replicateTransform};
    });
    NetPlacement placement;
    auto velocity = world.With<NetTransform>(transform, [&](NetTransform& value) noexcept {
        placement = value.Placement();
        return value.Velocity();
    });
    if (!now || !velocity) {
        return NetTouch::Structure;
    }

    if (now.Value().root != root_ || now.Value().follows != follows_ ||
        velocity.Value() != Vec3d()) {
        return NetTouch::Place;
    }

    // 자리를 보내지 않는 Actor는 저장된 자리에 있는 것으로 친다(6.52절).
    const KeptComponent* root = Find(root_);
    if (placement.mode == NetPlacementMode::None || root == nullptr) {
        return NetTouch::None;
    }

    return JudgeComponent(world, *root, placement);
}

NetTouch NetPlacedValues::JudgeComponent(World& world, const KeptComponent& kept,
                                         const NetPlacement& placement) const noexcept {
    auto now = NetPlacementSource::ReadValues(world, kept.component);
    auto replicated = world.With<Component>(
        kept.component, [](Component& value) noexcept { return value.IsReplicated(); });
    if (!now || !replicated) {
        return NetTouch::Structure;
    }

    const NetComponentValues& values = now.Value();
    const bool sent = kept.replicated || kept.ownFields;
    if (sent && (values.shown != kept.values.shown || replicated.Value() != kept.replicated)) {
        return NetTouch::Component;
    }

    if (placement.mode == NetPlacementMode::None) {
        return NetTouch::None; // 자리가 없거나, 루트라 NetTransform이 나른다
    }

    auto sameSocket =
        world.With<SceneComponent>(kept.component, [&](SceneComponent& scene) noexcept {
            return scene.AttachSocketName() == kept.socket.View();
        });
    const bool same = sameSocket && sameSocket.Value() && values.IsSamePlace(kept.values) &&
                      IsDirect(world, values.parent, placement);
    return same ? NetTouch::None : NetTouch::Place;
}

bool NetPlacedValues::IsDirect(World& world, ObjectHandle parent,
                               const NetPlacement& placement) noexcept {
    if (placement.mode != NetPlacementMode::Attached) {
        return parent.IsNull();
    }

    const ObjectHandle actor = placement.parent.Handle();
    if (parent.IsNull() || world.GetOwningActor(parent) != actor) {
        return false;
    }

    switch (placement.target) {
    case NetPlacementTarget::Part:
        return placement.part.Handle() == parent;
    case NetPlacementTarget::Declared:
        return DeclaredAt(world, actor, placement.declared) == parent;
    case NetPlacementTarget::Root:
        break;
    }

    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root && root.Value() == parent;
}

} // namespace rocks::net
