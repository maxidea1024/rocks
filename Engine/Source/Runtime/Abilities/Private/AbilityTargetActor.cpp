#include "AbilityTargetSieve.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityTargetActor.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// Actor의 루트이거나 그대로 SceneComponent다. 없으면 null이다.
ObjectHandle SceneOf(World& world, ObjectHandle object) noexcept {
    const auto root = world.With<Actor>(
        object, [](const Actor& actor) noexcept { return actor.RootComponent(); });
    return root ? root.Value() : object;
}

// object에서 socket을 가진 컴포넌트다. 없으면 null이다.
ObjectHandle SocketHolder(World& world, ObjectHandle object, StringView socket) noexcept {
    const auto holds = [&](ObjectHandle component) noexcept {
        const auto found =
            world.With<SceneComponent>(component, [&](const SceneComponent& scene) noexcept {
                return scene.HasSocket(socket);
            });
        return found && found.Value();
    };
    if (holds(object)) {
        return object;
    }

    ObjectHandle holder{};
    (void)world.With<Actor>(object, [&](const Actor& actor) noexcept {
        for (const ObjectHandle component : actor.Components()) {
            if (holds(component)) {
                holder = component;
                break;
            }
        }
    });
    return holder;
}

// scene의 socket이 있는 자리다. 크기는 버린다. scene이 없으면 원점이다.
Transform TransformOf(World& world, ObjectHandle scene, StringView socket) noexcept {
    const auto found = world.With<SceneComponent>(scene, [&](const SceneComponent& value) noexcept {
        return value.GetSocketTransform(socket, TransformSpace::World);
    });
    return found ? Transform(found.Value().rotation, found.Value().translation, Vec3d::One())
                 : Transform();
}

} // namespace

AbilityTargetActor::AbilityTargetActor(Allocator& allocator) noexcept : Actor(allocator) {
    // 카메라를 움직인 뒤다. 앞선 단계에서 찾으면 가늠쇠가 화면보다 한 프레임 늦는다.
    PrimaryTick().lateTick = true;
}

AbilityTargetActor::~AbilityTargetActor() noexcept {
}

ObjectHandle AbilityTargetActor::TargetingAbility() const noexcept {
    return task_ != nullptr ? task_->Owner() : ObjectHandle{};
}

ObjectHandle AbilityTargetActor::TargetingSystem() const noexcept {
    return task_ != nullptr ? task_->System() : ObjectHandle{};
}

ObjectHandle AbilityTargetActor::Avatar() const noexcept {
    return task_ != nullptr ? task_->avatar_ : ObjectHandle{};
}

void AbilityTargetActor::SubmitTargets() noexcept {
    if (task_ != nullptr) {
        task_->Submit();
    }
}

void AbilityTargetActor::CancelTargets() noexcept {
    if (task_ != nullptr) {
        task_->Cancel();
    }
}

void AbilityTargetActor::OnStartTargeting() noexcept {
}

void AbilityTargetActor::OnStopTargeting() noexcept {
}

void AbilityTargetActor::OnAim() noexcept {
}

bool AbilityTargetActor::CanConfirm() const noexcept {
    return true;
}

bool AbilityTargetActor::AcceptsTarget(ObjectHandle) const noexcept {
    return true;
}

bool AbilityTargetActor::Passes(ObjectHandle actor) const noexcept {
    World& world = GetWorld();
    AbilityTargetFilter single = filter;
    single.unique = false;
    detail::AbilityTargetSieve sieve(world, single, Avatar(), world.Objects().ObjectAllocator());
    const auto kept = sieve.Keeps(actor);
    return kept && kept.Value() && AcceptsTarget(actor);
}

Transform AbilityTargetActor::SourceTransform() noexcept {
    World& world = GetWorld();
    ObjectHandle object = source.object;
    ObjectHandle scene = object.IsNull() ? ObjectHandle{} : SceneOf(world, object);
    if (!world.With<SceneComponent>(scene, [](const SceneComponent&) noexcept {})) {
        object = Avatar();
        scene = SceneOf(world, object);
    }

    Transform at = TransformOf(world, scene, {});
    NamePool* const names = world.Objects().Names();
    if (!source.socket.IsNone() && names != nullptr) {
        const auto socket = names->Acquire(source.socket);
        const StringView name = socket ? socket.Value().View() : StringView();
        const ObjectHandle holder = SocketHolder(world, object, name);
        if (!holder.IsNull()) {
            at = TransformOf(world, holder, name);
        } else if (!socketReported_) {
            socketReported_ = true;
            Log::Warning(LogAbilities, "The target source of actor {Avatar} has no socket {Socket}",
                         world.GetEntityId(Avatar()), name);
        }
    }

    at.translation = at.translation + at.rotation.RotateVector(source.offset);
    return at;
}

ObjectHandle AbilityTargetActor::SourceActor() const noexcept {
    World& world = GetWorld();
    const auto owner = world.With<Component>(
        source.object, [](const Component& component) noexcept { return component.GetOwner(); });
    if (owner) {
        return owner.Value();
    }

    return source.object.IsNull() ? Avatar() : source.object;
}

void AbilityTargetActor::OnLateTick(const TickContext& context) noexcept {
    Actor::OnLateTick(context);
    if (task_ != nullptr && task_->KeepAiming()) {
        OnAim();
    }
}

void AbilityTargetActor::OnDestroy(EndPlayReason reason) noexcept {
    if (task_ != nullptr) {
        task_->LoseActor();
        StopTargeting();
    }

    Actor::OnDestroy(reason);
}

// --- WaitTargetsTask가 부르는 함수 ---

Result<void> AbilityTargetActor::CheckFilter() const noexcept {
    World& world = GetWorld();
    return detail::AbilityTargetSieve(world, filter, {}, world.Objects().ObjectAllocator()).Check();
}

void AbilityTargetActor::StartTargeting(WaitTargetsTask& task) noexcept {
    task_ = &task;
    socketReported_ = false;
    OnStartTargeting();
    // 재정의가 조준을 끝낼 수 있다.
    if (task_ != nullptr) {
        OnAim();
    }
}

void AbilityTargetActor::StopTargeting() noexcept {
    if (task_ != nullptr) {
        // 재정의가 능력을 끝낼 수 있다. 그때까지는 Avatar를 볼 수 있다.
        const SharedPtr<GameplayTask> hold = task_->SharedFromThis();
        OnStopTargeting();
        task_ = nullptr;
    }
}

Result<bool> AbilityTargetActor::Choose(AbilityTargetData& targets) noexcept {
    OnAim();
    if (task_ == nullptr || !CanConfirm()) {
        return Result<bool>::Success(false);
    }

    const auto collected = CollectTargets(targets);
    return collected ? Result<bool>::Success(true) : Result<bool>::Failure(collected.Error());
}

} // namespace rocks
