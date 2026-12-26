#include "AbilityTargetSieve.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityTargetActor.generated.h>
#include <Abilities/AbilityTargetActor.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/TargetReticle.generated.h>
#include <Abilities/TargetReticle.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

using Generated = GeneratedType<AbilityTargetActor>;

// Sparks가 재정의하는 함수 name의 ID다.
Guid ScriptFunctionId(World& world, StringView name) noexcept {
    const auto found =
        world.Objects().Types().FindFunctionByName(TypeIdOf<AbilityTargetActor>(), name);
    if (!found) {
        // 이 클래스의 객체가 있으면 함수도 등록되어 있다.
        platform::Fatal("A script function of AbilityTargetActor is not registered");
    }

    return found.Value().Schema().id;
}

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

Result<void> AbilityTargetActor::CheckSettings() const noexcept {
    World& world = GetWorld();
    if (!reticleScale.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!reticleClass.IsNull()) {
        if (const auto found = reticleClass.Resolve(world.Objects().Types()); !found) {
            return Result<void>::Failure(found.Error());
        }
    }

    return detail::AbilityTargetSieve(world, filter, {}, world.Objects().ObjectAllocator()).Check();
}

void AbilityTargetActor::OnStartTargeting() noexcept {
}

void AbilityTargetActor::OnStopTargeting() noexcept {
}

void AbilityTargetActor::OnAim() noexcept {
    // 재정의가 조준을 끝내거나 다른 조준을 시작할 수 있다. 그러면 찾은 것을 버린다.
    const WaitTargetsTask* const task = task_;
    const ObjectHandle found = ReceiveAim().Handle();
    const bool passes = task_ == task && !found.IsNull() && Passes(found);
    if (task_ == task) {
        aimed_ = passes ? found : ObjectHandle{};
    }
}

bool AbilityTargetActor::CanConfirm() const noexcept {
    return AskScript(canConfirmId_, "ReceiveCanConfirm", [&]() noexcept {
        return Generated::RocksScriptCall_ReceiveCanConfirm(*this);
    });
}

Vec3d AbilityTargetActor::AimLocation() const noexcept {
    const ObjectHandle aimed = AimActor();
    const auto place =
        GetWorld().With<Actor>(aimed.IsNull() ? Avatar() : aimed,
                               [](const Actor& actor) noexcept { return actor.ActorLocation(); });
    return place ? place.Value() : ActorLocation();
}

ObjectHandle AbilityTargetActor::AimActor() const noexcept {
    return aimed_;
}

Result<void> AbilityTargetActor::CollectTargets(AbilityTargetData& targets) noexcept {
    const ObjectHandle aimed = AimActor();
    return aimed.IsNull() ? Result<void>::Success()
                          : targets.AddActors(Span<const ObjectHandle>(&aimed, 1),
                                              SourceTransform().translation);
}

bool AbilityTargetActor::AcceptsTarget(ObjectHandle actor) const noexcept {
    return AskScript(acceptsTargetId_, "ReceiveAcceptsTarget", [&]() noexcept {
        return Generated::RocksScriptCall_ReceiveAcceptsTarget(*this, WeakObjectRef<Actor>(actor));
    });
}

WeakObjectRef<Actor> AbilityTargetActor::ReceiveAim() noexcept {
    return {};
}

Result<bool> AbilityTargetActor::ReceiveAcceptsTarget(WeakObjectRef<Actor>) const noexcept {
    return Result<bool>::Success(true);
}

Result<bool> AbilityTargetActor::ReceiveCanConfirm() const noexcept {
    return Result<bool>::Success(true);
}

template <class Ask>
bool AbilityTargetActor::AskScript(const Guid& function, StringView name,
                                   const Ask& ask) const noexcept {
    if (QueryScriptOverride(*this, function) != ScriptOverrideCheck::Overridden) {
        return true;
    }

    const auto outcome = ask();
    const ErrorCode error = outcome.called ? outcome.value.Value().Error() : outcome.reason;
    if (error == ErrorCode::None) {
        return outcome.value.Value().Value();
    }

    if (!scriptReported_) {
        scriptReported_ = true;
        Log::Warning(LogAbilities,
                     "'{Function}' of the target actor of actor {Avatar} did not answer ({Error}); "
                     "it counts as a refusal. More failures while it targets are not reported",
                     name, GetWorld().GetEntityId(Avatar()), ErrorCodeName(error));
    }

    return false;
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
        UpdateAim();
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

void AbilityTargetActor::StartTargeting(WaitTargetsTask& task) noexcept {
    task_ = &task;
    socketReported_ = false;
    scriptReported_ = false;
    aimed_ = {};
    acceptsTargetId_ = ScriptFunctionId(GetWorld(), "ReceiveAcceptsTarget");
    canConfirmId_ = ScriptFunctionId(GetWorld(), "ReceiveCanConfirm");
    OnStartTargeting();
    // 재정의가 조준을 끝내거나 다른 조준을 시작할 수 있다. 가늠쇠는 겨눈 자리에 만든다.
    if (task_ == &task) {
        OnAim();
    }

    if (task_ == &task) {
        SpawnReticle(task);
    }

    if (task_ == &task) {
        PlaceReticle();
    }
}

void AbilityTargetActor::SpawnReticle(const WaitTargetsTask& task) noexcept {
    if (reticleClass.IsNull()) {
        return;
    }

    World& world = GetWorld();
    SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), AimLocation(), reticleScale));
    params.owner = Handle();
    const auto spawned = world.SpawnActorDeferred(reticleClass.Id(), params);
    ErrorCode error = spawned.Error();
    if (spawned) {
        // 만드는 게임 코드가 조준을 끝내면 StopTargeting이 없앤다.
        reticle_ = spawned.Value();
        // 충돌이 남으면 가늠쇠를 겨누게 된다.
        const auto passable =
            world.With<TargetReticle>(reticle_, [](TargetReticle& reticle) noexcept {
                return reticle.SetActorEnableCollision(false);
            });
        error = passable ? world.FinishSpawning(spawned.Value()).Error() : passable.Error();
    }

    if (error != ErrorCode::None && task_ == &task) {
        Log::Error(LogAbilities, "The target reticle of actor {Avatar} could not be made: {Error}",
                   world.GetEntityId(Avatar()), ErrorCodeName(error));
        (void)world.DestroyActor(reticle_);
        reticle_ = {};
    }
}

void AbilityTargetActor::UpdateAim() noexcept {
    OnAim();
    PlaceReticle();
}

void AbilityTargetActor::PlaceReticle() noexcept {
    if (task_ == nullptr || reticle_.IsNull()) {
        return;
    }

    const Vec3d location = AimLocation();
    const Vec3d from = SourceTransform().translation;
    const ObjectHandle target = AimActor();
    const bool canChoose = CanConfirm();
    (void)GetWorld().With<TargetReticle>(reticle_, [&](TargetReticle& reticle) noexcept {
        reticle.Place(location, from, target, canChoose);
    });
}

void AbilityTargetActor::StopTargeting() noexcept {
    if (task_ != nullptr) {
        // 재정의가 능력을 끝낼 수 있다. 그때까지는 Avatar를 볼 수 있다.
        const SharedPtr<GameplayTask> hold = task_->SharedFromThis();
        OnStopTargeting();
        task_ = nullptr;
        if (!reticle_.IsNull()) {
            (void)GetWorld().DestroyActor(reticle_);
            reticle_ = {};
        }
    }
}

Result<bool> AbilityTargetActor::Choose(AbilityTargetData& targets) noexcept {
    const WaitTargetsTask* const task = task_;
    UpdateAim();
    if (task_ == nullptr || task_ != task || !CanConfirm()) {
        return Result<bool>::Success(false);
    }

    const auto collected = CollectTargets(targets);
    return collected ? Result<bool>::Success(true) : Result<bool>::Failure(collected.Error());
}

} // namespace rocks
