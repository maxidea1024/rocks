#include "NetWorldReceiver.h"

#include "NetDeclared.h"
#include "NetWorldScene.h"

#include <Core/Containers/InlineArray.h>
#include <NetGame/NetComponentState.generated.h>
#include <World/ActorPlacement.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 루트가 아닌 component를 받은 자리로 옮기고 받은 보임과 켜짐을 쓰는 부분이다(Docs/Design/
// GameNetworking 6.35절). 값은 부분인 NetComponentState에 있고, 옮기는 것 자체는 루트와
// 같다(MoveTo). 옮기거나 쓰는 동안 게임 코드가 돌 수 있으므로 그 뒤에는 다시 읽는다.
namespace rocks::net {
namespace {

// 이보다 멀면 이어진 이동으로 보지 않는다(cm). 부모에 대한 값만 오므로 빠르기를 어림하지 않는다.
constexpr double PartJumpDistance = 200.0;

bool IsEndingComponent(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    return !state || state.Value() == ComponentState::PendingDestroy;
}

} // namespace

bool NetWorldReceiver::ReadPart(NetObjectId id, ObjectHandle root, usize part,
                                ReceivedPart& out) const noexcept {
    const NetStateRef ref = replication_->StateOf(id, part);
    if (!ref.IsValid()) {
        return false;
    }

    uint32 declared = NetComponentState::NotDeclared;
    out.state = replication_->Store().Object(ref);
    auto read = world_.With<NetComponentState>(out.state, [&](NetComponentState& value) noexcept {
        declared = value.Declared();
        out.component = value.Part();
        out.placement = value.Placement();
        out.shown = value.Shown();
    });
    if (!read) {
        return false; // 배치 부분이 아니거나 이쪽 게임이 없앴다
    }

    out.declared = declared != NetComponentState::NotDeclared;
    if (out.declared) {
        out.component = DeclaredAt(world_, root, declared);
    }

    if (world_.GetOwningActor(out.component) != root) {
        out.component = ObjectHandle{};
    }

    return true;
}

usize NetWorldReceiver::FindPlacePart(NetObjectId id, ObjectHandle root,
                                      ObjectHandle component) const noexcept {
    const Received* entry = received_.Find(root);
    if (entry == nullptr || component.IsNull()) {
        return 0;
    }

    const usize count = replication_->PartCount(id);
    for (usize part = entry->baseParts; part < count; ++part) {
        ReceivedPart received;
        if (ReadPart(id, root, part, received) && received.component == component) {
            return part;
        }
    }

    return 0;
}

uint32 NetWorldReceiver::PartIndexOf(NetObjectId id, ObjectHandle object) const noexcept {
    const usize count = object.IsNull() ? 0 : replication_->PartCount(id);
    for (usize part = 1; part < count; ++part) {
        const NetStateRef ref = replication_->StateOf(id, part);
        if (ref.IsValid() && replication_->Store().Object(ref) == object) {
            return static_cast<uint32>(part);
        }
    }

    return 0;
}

bool NetWorldReceiver::IsPartPlaced(ObjectHandle root,
                                    const ReceivedPart& received) const noexcept {
    // 이쪽의 루트는 NetTransform이 옮긴다.
    return received.placement.mode != NetPlacementMode::None &&
           received.component != RootOf(world_, root) &&
           !IsEndingComponent(world_, received.component);
}

NetPlacementAnswer NetWorldReceiver::AskPart(NetObjectId id, usize part,
                                             const ReceivedPart& received) const noexcept {
    const Destination to = FindDestination(id, part, received.placement);
    if (!to.ready) {
        return NetPlacementAnswer{.state = NetPlacementState::Missing,
                                  .blocker = to.blocker,
                                  .blockerPart = to.blockerPart,
                                  .part = static_cast<uint32>(part)};
    }

    NetPlacementAnswer answer = AskAbove(to.component, received.component, false);
    answer.part = static_cast<uint32>(part);
    return answer;
}

bool NetWorldReceiver::HasPlace(ObjectHandle object) const noexcept {
    // NetWorldReplication::SyncComponent가 배치 부분을 더하는 것과 같다.
    return static_cast<bool>(world_.With<SceneComponent>(object, [](SceneComponent&) noexcept {}));
}

NetPlacementAnswer NetWorldReceiver::PartPlacementOf(NetObjectId id, ObjectHandle root,
                                                     ObjectHandle object) const noexcept {
    auto state = world_.GetActorState(root);
    const bool starting = state && state.Value() == ActorState::Constructed;
    // 자기 Actor에 딸렸으면 Actor가 시작하기를 기다린다.
    NetPlacementAnswer inActor =
        starting ? NetPlacementAnswer{.state = NetPlacementState::Missing, .blocker = id}
                 : NetPlacementAnswer{};
    ReceivedPart received;
    usize part = PartIndexOf(id, object);
    if (!ReadPart(id, root, part, received)) {
        part = FindPlacePart(id, root, object);
        if (part == 0 || !ReadPart(id, root, part, received)) {
            return inActor;
        }
    }

    inActor.part = static_cast<uint32>(part);
    if (!IsPartPlaced(root, received)) {
        return inActor;
    }

    NetPlacementAnswer answer = AskPart(id, part, received);
    if (starting && answer.state == NetPlacementState::Ready &&
        received.placement.mode == NetPlacementMode::Attached &&
        received.placement.parent.Handle() == root) {
        answer = inActor;
        answer.blockerPart = FindDestination(id, part, received.placement).blockerPart;
    }

    return answer;
}

usize NetWorldReceiver::FirstToMove(NetObjectId id, ObjectHandle root, usize part,
                                    const NetFieldMask& parts,
                                    Span<const ObjectHandle> components) const noexcept {
    // 받은 값끼리 고리면 돌아온다. 부분의 수보다 많이 걷지 않는다.
    for (usize step = replication_->PartCount(id); step != 0; --step) {
        ReceivedPart received;
        if (!ReadPart(id, root, part, received)) {
            return part;
        }

        const ObjectHandle above = FindDestination(id, part, received.placement).component;
        usize next = 0;
        for (usize number = 1; !above.IsNull() && next == 0 && number < components.Size();
             ++number) {
            next = components[number] == above ? number : 0;
        }

        if (next == 0 || !parts.Test(next)) {
            return part;
        }

        part = next;
    }

    return part;
}

NetPartsPlaced NetWorldReceiver::PlaceParts(NetObjectId id, ObjectHandle root,
                                            const NetFieldMask& parts) noexcept {
    NetPartsPlaced placed;
    NetFieldMask left = parts;
    const usize count = replication_->PartCount(id);
    // 부분마다 다시 찾으면 모두 읽기를 부분의 수의 제곱만큼 한다. 옮기는 동안 게임 코드가 없앨 수는
    // 있어도 다른 component로 바뀌지는 않는다. 없앤 것은 MovePart가 다시 읽어 안다.
    InlineArray<ObjectHandle, NetMaxObjectParts> components;
    for (usize part = 0; part < count; ++part) {
        ReceivedPart received;
        const bool placed = part != 0 && parts.Test(part) && ReadPart(id, root, part, received);
        components.PushBack(placed ? received.component : ObjectHandle{});
    }

    // 먼저 옮긴 것이 다른 것의 고리를 풀 수 있다. 하나도 옮기지 못할 때까지 한다.
    for (bool moved = true; moved;) {
        moved = false;
        placed.waiting = NetPlacementAnswer{};
        placed.failed = false;
        NetFieldMask untried = left;
        for (usize part = 1; part < count; ++part) {
            while (untried.Test(part)) {
                if (PhaseOf(root, root) == NetObjectPhase::Ending) {
                    return NetPartsPlaced{.done = parts}; // 통지를 받은 코드가 없앴다
                }

                const usize first = FirstToMove(id, root, part, untried, components.View());
                untried.Clear(first);
                NetPlacementAnswer answer;
                switch (MovePart(id, root, first, answer)) {
                case PartMove::Done:
                    left.Clear(first);
                    placed.done.Set(first);
                    moved = true;
                    break;
                case PartMove::Waits:
                    if (placed.waiting.state == NetPlacementState::Ready ||
                        answer.state == NetPlacementState::Cycle) {
                        placed.waiting = answer;
                    }

                    break;
                case PartMove::Failed:
                    placed.failed = true;
                    break;
                }
            }
        }
    }

    return placed;
}

NetWorldReceiver::PartMove NetWorldReceiver::MovePart(NetObjectId id, ObjectHandle root, usize part,
                                                      NetPlacementAnswer& answer) noexcept {
    ReceivedPart received;
    if (!ReadPart(id, root, part, received)) {
        return PartMove::Done;
    }

    // 붙을 곳을 기다리는 동안에도 숨긴 것은 숨어야 한다.
    WriteShown(received);
    NetComponentApplied applied;
    const auto readApplied = [&applied](NetComponentState& value) noexcept {
        applied = value.Applied();
    };
    if (!ReadPart(id, root, part, received) ||
        !world_.With<NetComponentState>(received.state, readApplied)) {
        return PartMove::Done;
    }

    const ObjectHandle component = received.component;
    const NetPlacement& placement = received.placement;
    const auto writeApplied = [&](uint8 follows) noexcept {
        (void)world_.With<NetComponentState>(received.state,
                                             [&](NetComponentState& value) noexcept {
                                                 value.Applied().component = component;
                                                 value.Applied().follows = follows;
                                                 value.Applied().teleports = placement.teleports;
                                             });
    };
    if (!IsPartPlaced(root, received)) {
        (void)world_.SetComponentMovedByServer(component, false);
        writeApplied(NetComponentApplied::NoFollows);
        return PartMove::Done;
    }

    const bool follows = placement.Follows();
    const bool known = applied.component == component;
    if (!follows && known && applied.follows == placement.follows) {
        return PartMove::Done; // 이쪽이 옮기는 것이고, 끈 때의 자리는 이미 썼다
    }

    answer = AskPart(id, part, received);
    if (answer.state != NetPlacementState::Ready) {
        return PartMove::Waits;
    }

    if (follows) {
        (void)world_.SetComponentMovedByServer(component, true);
    }

    MoveRequest request;
    request.part = part;
    request.named = component;
    request.component = component;
    request.restarts = !known || applied.follows == NetComponentApplied::NoFollows ||
                       applied.teleports != placement.teleports;
    request.reach = PartJumpDistance;
    if (!MoveTo(id, placement, request)) {
        // 떼는 통지를 받은 코드가 붙을 곳을 없앴거나 아래에 두었으면 기다리는 것이다.
        answer = AskPart(id, part, received);
        return answer.state != NetPlacementState::Ready ? PartMove::Waits : PartMove::Failed;
    }

    writeApplied(placement.follows);
    if (!follows) {
        (void)world_.SetComponentMovedByServer(component, false);
    }

    return PartMove::Done;
}

void NetWorldReceiver::WriteShown(const ReceivedPart& received) noexcept {
    const ObjectHandle component = received.component;
    if (IsEndingComponent(world_, component)) {
        return;
    }

    // 받은 component인지는 소리와 효과가 스스로 없어지는지를 정한다.
    (void)world_.SetComponentReceived(component, true);
    // 시작하는 동안 OnAwake가 덮을 수 있다. 끝낸 뒤에 한 번 더 쓴다.
    auto state = world_.GetComponentState(component);
    const bool started = state && state.Value() != ComponentState::Constructed;
    bool first = false;
    NetComponentShown before;
    const NetComponentShown& now = received.shown;
    auto noted =
        world_.With<NetComponentState>(received.state, [&](NetComponentState& value) noexcept {
            NetComponentApplied& applied = value.Applied();
            first = !applied.hasShown;
            before = applied.shown;
            applied.hasShown = started;
            applied.shown = now;
        });
    if (!noted) {
        return;
    }

    // 이쪽이 일부러 숨긴 것을 다른 값이 바뀔 때마다 다시 보이지 않는다.
    (void)world_.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        if (first || before.visible != now.visible) {
            scene.SetVisibility(now.visible);
        }

        if (first || before.hiddenInGame != now.hiddenInGame) {
            scene.SetHiddenInGame(now.hiddenInGame);
        }
    });
    if (received.declared && (first || before.enabled != now.enabled)) {
        (void)world_.With<Component>(
            component, [&](Component& value) noexcept { return value.SetEnabled(now.enabled); });
    }
}

bool NetWorldReceiver::HoldParts(NetObjectId id, ObjectHandle root,
                                 const NetFieldMask& parts) noexcept {
    bool any = false;
    const usize count = replication_->PartCount(id);
    for (usize part = 1; part < count; ++part) {
        ReceivedPart received;
        if (!parts.Test(part) || !ReadPart(id, root, part, received) ||
            !IsPartPlaced(root, received)) {
            continue;
        }

        // 시작하지 않은 것은 아직 보이지 않는다.
        auto state = world_.GetComponentState(received.component);
        if (!state || state.Value() == ComponentState::Constructed ||
            AskPart(id, part, received).state == NetPlacementState::Ready) {
            continue;
        }

        if (received.placement.Follows()) {
            (void)world_.SetComponentMovedByServer(received.component, true);
        }

        any = DetachMisplaced(id, part, received.component, received.placement) || any;
    }

    return any;
}

void NetWorldReceiver::PrepareParts(NetObjectId id, ObjectHandle root) noexcept {
    NetFieldMask parts;
    const usize count = replication_->PartCount(id);
    for (usize part = 1; part < count; ++part) {
        ReceivedPart received;
        if (ReadPart(id, root, part, received) &&
            !replication_->Store().IsDirty(replication_->StateOf(id, part))) {
            parts.Set(part);
        }
    }

    if (parts.IsEmpty()) {
        return;
    }

    const NetPartsPlaced placed = PlaceParts(id, root, parts);
    for (usize part = 1; part < count; ++part) {
        ReceivedPart received;
        if (!parts.Test(part) || placed.done.Test(part) || !ReadPart(id, root, part, received) ||
            !IsPartPlaced(root, received)) {
            continue;
        }

        // Actor와 함께 시작하는 것은 붙을 곳을 기다리지 못한다. 이쪽이 움직이지는 않게 한다.
        const Received* entry = received_.Find(root);
        const bool startsWithActor =
            received.declared ||
            (entry != nullptr && PartIndexOf(id, received.component) < entry->baseParts);
        if (startsWithActor && received.placement.Follows()) {
            (void)world_.SetComponentMovedByServer(received.component, true);
        }
    }
}

void NetWorldReceiver::ReleasePart(ObjectHandle root, ObjectHandle state) noexcept {
    uint32 declared = NetComponentState::NotDeclared;
    ObjectHandle component;
    auto read = world_.With<NetComponentState>(state, [&](NetComponentState& value) noexcept {
        declared = value.Declared();
        component = value.Part();
    });
    if (!read) {
        return;
    }

    if (declared != NetComponentState::NotDeclared) {
        component = DeclaredAt(world_, root, declared);
        (void)world_.SetComponentReceived(component, false);
    }

    (void)world_.SetComponentMovedByServer(component, false);
}

} // namespace rocks::net
