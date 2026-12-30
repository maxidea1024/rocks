#include "PrefabPartialSpawn.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::prefab_partial_spawn {

namespace {

constexpr LogCategory LogPrefabPartial{"Prefab"};

Result<void> RejectPartial(const PrefabArchetype& archetype, StringView what,
                           uint32 number) noexcept {
    Log::Error(LogPrefabPartial, "Prefab {Prefab} cannot spawn a part of itself: {What} ({Number})",
               archetype.Asset().value, what, number);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> BuildPartialPlan(const PrefabArchetype& archetype, const PrefabPartialSpawn& partial,
                              PartialPlan& out) noexcept {
    const Span<const uint32> all = archetype.Roots();
    const usize chosen = partial.roots.IsEmpty() ? all.Size() : partial.roots.Size();
    if (!out.roots.TryReserve(chosen) || !out.rootGuids.TryReserve(chosen)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < chosen; ++index) {
        const uint32 root =
            partial.roots.IsEmpty() ? static_cast<uint32>(index) : partial.roots[index];
        if (root >= all.Size()) {
            return RejectPartial(archetype, "it has no such root actor", root);
        }

        if (!partial.roots.IsEmpty() && index > 0 && root <= partial.roots[index - 1]) {
            return RejectPartial(archetype, "the root actors are not in increasing order", root);
        }

        (void)out.roots.TryPushBack(all[root]);
        (void)out.rootGuids.TryPushBack(archetype.NodeEntity(all[root]));
    }

    for (usize index = 0; index < partial.removedRoots.Size(); ++index) {
        const uint32 root = partial.removedRoots[index];
        if (root >= all.Size() || (index > 0 && root <= partial.removedRoots[index - 1])) {
            return RejectPartial(archetype, "a removed root actor number does not fit", root);
        }
    }

    if (chosen == all.Size() && partial.omitted.IsEmpty() && partial.removedRoots.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!partial.omitted.IsEmpty() && chosen != 1) {
        return RejectPartial(archetype, "omitted components need exactly one root actor",
                             static_cast<uint32>(chosen));
    }

    const uint32 count = archetype.NodeCount();
    if (!out.skip.TryResize(count) || !out.missing.TryReserve(all.Size() - chosen)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize next = 0;
    usize nextRemoved = 0;
    for (usize root = 0; root < all.Size(); ++root) {
        const bool kept = next < out.roots.Size() && out.roots[next] == all[root];
        const bool removed =
            nextRemoved < partial.removedRoots.Size() && partial.removedRoots[nextRemoved] == root;
        next += kept ? 1 : 0;
        nextRemoved += removed ? 1 : 0;
        if (kept && removed) {
            return RejectPartial(archetype, "a chosen root actor is also removed",
                                 static_cast<uint32>(root));
        }

        // 자손은 아래에서 루트의 표지를 따른다.
        out.skip[all[root]] = kept ? 0 : 1;
        if (!kept) {
            (void)out.missing.TryPushBack(
                PartialPlan::MissingRoot{archetype.NodeEntity(all[root]), removed});
        }
    }

    for (uint32 node = 0; node < count; ++node) {
        // 선언 subobject 노드는 소유 객체를 따라 빠진다. 직접 표지할 수 없다.
        if (!(archetype.NodeType(node).type == TypeId{})) {
            out.skip[node] = out.skip[all[archetype.NodeRoot(node)]];
        }
    }

    if (partial.omitted.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const uint32> components =
        archetype.RootComponents(archetype.NodeRoot(out.roots[0]));
    uint32 before = 0;
    for (const uint16 number : partial.omitted) {
        if (number <= before || number > components.Size()) {
            return RejectPartial(archetype, "an omitted component number does not fit", number);
        }

        before = number;
        const uint32 node = components[number - 1u];
        if (archetype.NodeType(node).type == TypeId{}) {
            return RejectPartial(archetype, "a component its class declares cannot be omitted",
                                 number);
        }

        out.skip[node] = 1;
    }

    return Result<void>::Success();
}

Result<void> AddMissingEntities(const PartialPlan& plan,
                                Result<Guid> (*issue)(void* user, Guid old) noexcept, void* user,
                                Array<EntityRemap>& out) noexcept {
    for (const PartialPlan::MissingRoot& root : plan.missing) {
        EntityRemap entry{root.entity, Guid{}};
        if (!root.removed) {
            auto issued = issue(user, entry.from);
            if (!issued) {
                return Result<void>::Failure(issued.Error());
            }

            entry.to = issued.Value();
        }

        if (auto added = out.TryPushBack(entry); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AdoptParts::Add(World& world, const PrefabArchetype& archetype,
                             Span<const uint32> roots, Span<const ObjectHandle> nodes,
                             Span<const ObjectHandle> added,
                             const PrefabPartialSpawn* partial) noexcept {
    if (auto pushed =
            starts_.TryPushBack(Start{actors_.Size(), parts_.Size(), removedRoots_.Size()});
        !pushed) {
        return pushed;
    }

    if (partial != nullptr) {
        if (auto taken = removedRoots_.TryAppend(partial->removedRoots); !taken) {
            return taken;
        }
    } else if (!nodes.IsEmpty()) {
        const Span<const uint32> all = archetype.Roots();
        for (usize root = 0; root < all.Size(); ++root) {
            if (!nodes[all[root]].IsNull()) {
                continue;
            }

            if (auto pushed = removedRoots_.TryPushBack(static_cast<uint32>(root)); !pushed) {
                return pushed;
            }
        }
    }

    for (const uint32 root : roots) {
        if (root >= archetype.NodeCount()) {
            // override가 더한 루트다. 원형에 자리가 없으므로 번호도 없다.
            if (auto pushed = actors_.TryPushBack(PrefabAdoptActor{}); !pushed) {
                return pushed;
            }

            continue;
        }

        if (auto made = AddActor(world, archetype, root, nodes, added); !made) {
            return made;
        }
    }

    return Result<void>::Success();
}

Result<void> AdoptParts::AddActor(World& world, const PrefabArchetype& archetype, uint32 node,
                                  Span<const ObjectHandle> nodes,
                                  Span<const ObjectHandle> added) noexcept {
    // 원형에 노드가 없는 것을 가리키는 표지다.
    constexpr uint32 AddedComponent = NumericLimits<uint32>::Max();
    PrefabAdoptActor actor;
    actor.root = archetype.NodeRoot(node);
    Array<ObjectHandle> live(actors_.GetAllocator());
    auto read = world.With<Actor>(nodes[node], [&](Actor& value) noexcept -> Result<void> {
        return live.TryAppend(value.Components());
    });
    if (!read) {
        return read;
    }

    const Span<const uint32> components = archetype.RootComponents(actor.root);
    numbers_.Clear();
    if (auto reserved = numbers_.Reserve(live.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle component : live) {
        if (!component.IsNull()) {
            (void)numbers_.Insert(component, 0u);
        }
    }

    for (usize index = 0; index < components.Size(); ++index) {
        // 목록에 없는 것은 World가 이 Actor의 component로 보지 않는다. 만들지 않은 것과 같다.
        uint32* number = numbers_.Find(nodes[components[index]]);
        if (number != nullptr) {
            *number = static_cast<uint32>(index + 1);
        }

        if (auto pushed =
                AddPart(actor, number != nullptr ? nodes[components[index]] : ObjectHandle{});
            !pushed) {
            return pushed;
        }
    }

    for (const ObjectHandle component : added) {
        // 원형 노드를 이어받은 것은 이미 번호가 있다.
        if (uint32* number = numbers_.Find(component); number != nullptr && *number == 0) {
            *number = AddedComponent;
        }
    }

    // 원형을 저장한 뒤 클래스에 더한 것과 생성자가 만든 것이다. 두 쪽의 클래스가 같으므로 차례도
    // 같다.
    for (const ObjectHandle component : live) {
        uint32* number = component.IsNull() ? nullptr : numbers_.Find(component);
        if (number != nullptr && *number == 0) {
            *number = AddedComponent;
            if (auto pushed = AddPart(actor, component); !pushed) {
                return pushed;
            }
        }
    }

    return actors_.TryPushBack(actor);
}

Result<void> AdoptParts::AddPart(PrefabAdoptActor& actor, ObjectHandle component) noexcept {
    ++actor.componentCount;
    if (actor.componentCount > NumericLimits<uint16>::Max()) {
        return Result<void>::Success();
    }

    ++actor.partCount;
    return parts_.TryPushBack(
        PrefabAdoptPart{static_cast<uint16>(actor.componentCount), component});
}

void AdoptParts::Fill(usize instance, PrefabAdoption& out) const noexcept {
    const Start first = starts_[instance];
    const Start last = instance + 1 < starts_.Size()
                           ? starts_[instance + 1]
                           : Start{actors_.Size(), parts_.Size(), removedRoots_.Size()};
    out.actors = actors_.View().Slice(first.actor, last.actor - first.actor);
    out.parts = parts_.View().Slice(first.part, last.part - first.part);
    out.removedRoots =
        removedRoots_.View().Slice(first.removedRoot, last.removedRoot - first.removedRoot);
}

} // namespace rocks::prefab_partial_spawn
