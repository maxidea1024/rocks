#include "ControlRigTickOrder.h"

#include "ControlRigDriverSubsystem.h"

#include <Core/Hash/TypeHash.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/ComponentMovers.h>

namespace rocks::detail {

namespace control_rig_tick_order {

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    const auto owner = world.With<Component>(
        component, [](const Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

ObjectHandle ParentOf(World& world, ObjectHandle scene) noexcept {
    const auto parent = world.With<SceneComponent>(
        scene, [](const SceneComponent& value) noexcept { return value.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

bool Has(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
    for (const ObjectHandle value : handles) {
        if (value == handle) {
            return true;
        }
    }

    return false;
}

uint64 Mix(uint64 seed, ObjectHandle handle) noexcept {
    return HashCombine(seed, Hash<ObjectHandle>{}(handle));
}

// scene에서 위로 올라가며 부모와, 이동 컴포넌트가 더해지고 빠지는 것을 섞는다.
uint64 MixChain(World& world, uint64 seed, ObjectHandle scene) noexcept {
    for (; !scene.IsNull(); scene = ParentOf(world, scene)) {
        seed = Mix(seed, scene);
        (void)world.With<Actor>(OwnerOf(world, scene), [&](const Actor& actor) noexcept {
            seed = HashCombine(seed, actor.Components().Size());
        });
    }

    return HashCombine(seed, 0);
}

} // namespace control_rig_tick_order

bool ControlRigTickOrder::Contains(const Array<Edge>& edges, const Edge& edge) noexcept {
    for (const Edge& existing : edges) {
        if (existing == edge) {
            return true;
        }
    }

    return false;
}

uint64 ControlRigTickOrder::SignatureOf(World& world, ObjectHandle rig,
                                        Span<const ObjectHandle> inputs,
                                        Span<const ObjectHandle> outputs,
                                        Span<const ObjectHandle> posed) noexcept {
    const auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>();
    uint64 seed = drivers != nullptr ? drivers->Serial() : 0;
    seed = control_rig_tick_order::MixChain(world, seed, rig);
    for (const ObjectHandle input : inputs) {
        seed = control_rig_tick_order::MixChain(world, seed, input);
    }

    seed = HashCombine(seed, inputs.Size());
    for (const ObjectHandle output : outputs) {
        seed = control_rig_tick_order::Mix(seed, output);
    }

    seed = HashCombine(seed, outputs.Size());
    for (const ObjectHandle mesh : posed) {
        seed = control_rig_tick_order::Mix(seed, mesh);
    }

    return seed;
}

Result<void> ControlRigTickOrder::CollectMovers(World& world, ObjectHandle scene) noexcept {
    const auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>();
    for (; !scene.IsNull(); scene = control_rig_tick_order::ParentOf(world, scene)) {
        if (auto collected = CollectComponentMovers(world, scene, before_); !collected) {
            return collected;
        }

        if (auto noted = read_.TryPushBack(scene); !noted) {
            return noted;
        }

        // 스스로 움직이는 컴포넌트와, 자기 컴포넌트를 옮기는 Actor다.
        Result<void> added = before_.TryPushBack(scene);
        if (added) {
            added = before_.TryPushBack(control_rig_tick_order::OwnerOf(world, scene));
        }

        if (drivers != nullptr) {
            drivers->ForEachDriver(scene, [&](ObjectHandle driver) noexcept {
                if (added) {
                    added = before_.TryPushBack(driver);
                }
            });
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigTickOrder::CollectWanted(World& world, ObjectHandle rig,
                                                Span<const ObjectHandle> inputs,
                                                Span<const ObjectHandle> outputs,
                                                Span<const ObjectHandle> posed) noexcept {
    wanted_.Clear();
    before_.Clear();
    read_.Clear();
    if (auto collected = CollectMovers(world, rig); !collected) {
        return collected;
    }

    for (const ObjectHandle input : inputs) {
        if (auto collected = CollectMovers(world, input); !collected) {
            return collected;
        }
    }

    for (const ObjectHandle before : before_) {
        const Edge edge{rig, before, TickEdgeSource::Target};
        // 뒤의 단계에 있는 것을 기다리면 rig와 출력까지 그 단계로 밀린다.
        // 자세를 줄 메시는 rig가 거기에 붙어 있어도 뒤에 돈다.
        if (before == rig || control_rig_tick_order::Has(posed, before) ||
            Contains(wanted_, edge) || !CanTickBefore(world, before, rig)) {
            continue;
        }

        if (auto added = wanted_.TryPushBack(edge); !added) {
            return added;
        }
    }

    const usize inputEdges = wanted_.Size();
    for (const ObjectHandle output : outputs) {
        // 입력으로도 쓰는 것이면 입력의 순서만 건다.
        bool isInput = false;
        for (usize index = 0; index < inputEdges; ++index) {
            isInput = isInput || wanted_[index].before == output;
        }

        const Edge edge{output, rig, TickEdgeSource::Framework};
        if (isInput || Contains(wanted_, edge) || !CanTickBefore(world, rig, output)) {
            continue;
        }

        if (auto added = wanted_.TryPushBack(edge); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigTickOrder::Update(World& world, ObjectHandle rig,
                                         Span<const ObjectHandle> inputs,
                                         Span<const ObjectHandle> outputs,
                                         Span<const ObjectHandle> posed) noexcept {
    const uint64 signature = SignatureOf(world, rig, inputs, outputs, posed);
    if (isCurrent_ && signature == signature_) {
        return Result<void>::Success();
    }

    if (auto collected = CollectWanted(world, rig, inputs, outputs, posed); !collected) {
        return collected;
    }

    if (auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>()) {
        if (auto set = drivers->SetRead(rig, read_.View()); !set) {
            return set;
        }
    }

    // 여기부터는 도중에 메모리가 모자라도 다음에 처음부터 다시 맞춘다.
    isCurrent_ = false;
    // 걸 자리를 먼저 마련해야 건 간선을 잊지 않는다.
    if (auto reserved = edges_.TryReserve(edges_.Size() + wanted_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = edges_.Size(); index > 0; --index) {
        const Edge edge = edges_[index - 1];
        if (!Contains(wanted_, edge)) {
            (void)world.RemoveTickPrerequisite({edge.after}, {edge.before}, edge.source);
            (void)edges_.TryRemoveAtSwap(index - 1);
        }
    }

    const ObjectHandle parent = control_rig_tick_order::ParentOf(world, rig);
    const bool isParentPosed = control_rig_tick_order::Has(posed, parent);
    if (auto waited = WaitForParent(world, rig, isParentPosed ? parent : ObjectHandle{}); !waited) {
        return waited;
    }

    for (const Edge& edge : wanted_) {
        if (Contains(edges_, edge)) {
            continue;
        }

        // Tick하지 않는 것처럼 걸 수 없는 것은 기다릴 까닭도 없다. 순환은 World가 알린다.
        auto added = world.AddTickPrerequisite({edge.after}, {edge.before}, edge.source);
        if (added) {
            (void)edges_.TryPushBack(edge);
        } else if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }
    }

    signature_ = signature;
    isCurrent_ = true;
    return Result<void>::Success();
}

void ControlRigTickOrder::Clear(World& world) noexcept {
    for (const Edge& edge : edges_) {
        (void)world.RemoveTickPrerequisite({edge.after}, {edge.before}, edge.source);
    }

    edges_.Clear();
    // 걸지 못했으면 부모를 기억해 두므로 다음 Update가 다시 한다.
    (void)WaitForParent(world, rig_, {});
    isCurrent_ = false;
}

Result<void> ControlRigTickOrder::WaitForParent(World& world, ObjectHandle rig,
                                                ObjectHandle posedParent) noexcept {
    if (posedParent == ignoredParent_) {
        return Result<void>::Success();
    }

    // 그 사이에 떼었거나 다시 붙였으면 World가 이미 맞췄다.
    if (!ignoredParent_.IsNull() &&
        control_rig_tick_order::ParentOf(world, rig) == ignoredParent_) {
        auto added = world.AddTickPrerequisite({rig}, {ignoredParent_}, TickEdgeSource::Attachment);
        if (!added && added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }
    }

    if (!posedParent.IsNull()) {
        (void)world.RemoveTickPrerequisite({rig}, {posedParent}, TickEdgeSource::Attachment);
    }

    ignoredParent_ = posedParent;
    rig_ = rig;
    return Result<void>::Success();
}

} // namespace rocks::detail
