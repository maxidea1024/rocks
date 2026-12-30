#include <EnginePlume/EffectSpawn.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EnginePlume/EffectActor.generated.h>
#include <EnginePlume/EffectActor.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Platform/Atomics.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

#include "EnginePlumeLog.h"

// 효과 생성 함수다(Docs/Design/Plume/08-Simulation/08.24-Pu5h4SpawnFunctions.ko.md 8.24.2절 — UE
// UNiagaraFunctionLibrary::SpawnSystemAtLocation·SpawnSystemAttached).
namespace rocks {

namespace {

// 크기 성분 0이다(역수가 없다).
constexpr double NoScale = 0.0;

// AutoRelease 경고를 이미 냈는지다(프로세스에 한 번 — PUD165).
platform::Atomic<uint32> autoReleaseWarned{0};

// 풀 방식 검사다: ManualRelease는 Unsupported, AutoRelease는 경고 한 번 뒤 None으로 돈다.
Result<void> CheckPoolMethod(EffectPoolMethod method) noexcept {
    switch (method) {
    case EffectPoolMethod::None:
        return Result<void>::Success();
    case EffectPoolMethod::AutoRelease:
        if (autoReleaseWarned.Exchange<platform::MemoryOrder::Relaxed>(1) == 0) {
            Log::Warning(LogEnginePlume,
                         "Effect pool method AutoRelease is not supported yet; the effect runs "
                         "without pooling");
        }

        return Result<void>::Success();
    case EffectPoolMethod::ManualRelease:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 효과를 그릴 수 있는 World인가(PlumeWorldSubsystem이 있고 정리되지 않음 — PUD159).
bool CanSpawnEffects(World& world) noexcept {
    const PlumeWorldSubsystem* subsystem = world.GetSubsystem<PlumeWorldSubsystem>();
    return subsystem != nullptr && !subsystem->IsCleanedUp();
}

// 만든 컴포넌트에 생성 값을 넣는다(UE CreateNiagaraSystem — 자동 활성은 끄고 함수가 활성한다).
Result<void> PrepareEffect(World& world, ObjectHandle component,
                           const SoftObjectRef<PlumeSystem>& system,
                           const EffectSpawnOptions& options) noexcept {
    return world.With<EffectComponent>(component, [&](EffectComponent& effect) noexcept {
        effect.autoActivate = false;
        effect.autoDestroy = options.autoDestroy;
        return effect.SetSystem(system);
    });
}

// options.autoActivate면 활성한다(UE Activate(true)).
Result<void> ActivateEffect(World& world, ObjectHandle component,
                            const EffectSpawnOptions& options) noexcept {
    if (!options.autoActivate) {
        return Result<void>::Success();
    }

    return world.With<EffectComponent>(
        component, [](EffectComponent& effect) noexcept { effect.Activate(true); });
}

// attachTo socket의 월드 크기다(UE GetSocketTransform(socket).GetScale3D() — 부모 사슬 크기 ×
// socket 크기, 축별 곱이라 반사 부호가 원래 축에 남는다).
Result<Vec3d> SocketWorldScale(World& world, ObjectHandle attachTo, StringView socket) noexcept {
    return world.With<SceneComponent>(attachTo, [&](SceneComponent& scene) noexcept {
        auto local = scene.GetSocketTransform(socket, TransformSpace::Component);
        if (!local) {
            return Result<Vec3d>::Failure(local.Error());
        }

        const Vec3d parent = scene.WorldScale3D();
        const Vec3d& inSocket = local.Value().scale;
        return Result<Vec3d>::Success(
            Vec3d(parent.x * inSocket.x, parent.y * inSocket.y, parent.z * inSocket.z));
    });
}

// 붙인 뒤 둘 상대 변환과 부착 규칙이다(PUD193). KeepWorldPosition은 붙이기 전 월드 변환(= 인자
// 변환)을 KeepWorldTransform이 지킨다. SnapToTarget은 상대 크기를 UE 식(인자 크기 × socket 월드
// 크기의 역수)으로 직접 정한다 — 0 성분은 InvalidArgument다(UE GetSafeScaleReciprocal은 0으로 둔다
// — 조용히 바꾸지 않는다).
struct EffectPlacement {
    Transform relative;
    AttachmentRules rules;
};

Result<EffectPlacement> PlacementOf(World& world, ObjectHandle attachTo, StringView socket,
                                    const Transform& transform,
                                    EffectAttachLocation location) noexcept {
    EffectPlacement placement{transform, AttachmentRules::KeepRelativeTransform()};
    switch (location) {
    case EffectAttachLocation::KeepWorldPosition:
        placement.rules = AttachmentRules::KeepWorldTransform();
        break;
    case EffectAttachLocation::SnapToTarget: {
        auto scale = SocketWorldScale(world, attachTo, socket);
        if (!scale) {
            return Result<EffectPlacement>::Failure(scale.Error());
        }

        const Vec3d& parent = scale.Value();
        if (parent.x == NoScale || parent.y == NoScale || parent.z == NoScale) {
            return Result<EffectPlacement>::Failure(ErrorCode::InvalidArgument);
        }

        placement.relative.scale = Vec3d(transform.scale.x / parent.x, transform.scale.y / parent.y,
                                         transform.scale.z / parent.z);
        break;
    }
    case EffectAttachLocation::KeepRelativeOffset:
    case EffectAttachLocation::SnapToTargetIncludingScale:
        break;
    }

    return Result<EffectPlacement>::Success(placement);
}

// 등록 전 컴포넌트에 상대 변환을 넣고 attachTo의 socket에 붙인다(UE SetupAttachment).
Result<void> AttachEffect(World& world, ObjectHandle component, ObjectHandle attachTo,
                          StringView socket, const EffectPlacement& placement) noexcept {
    return world.With<EffectComponent>(
        component, [&](EffectComponent& effect) noexcept -> Result<void> {
            if (auto placed = effect.SetRelativeTransform(placement.relative); !placed) {
                return placed;
            }

            return effect.AttachTo(attachTo, placement.rules, socket);
        });
}

// FinishSpawning·FinishAddingComponent 뒤 컴포넌트가 등록돼 살아 있는가(Actor 진행은 컴포넌트
// 등록 실패를 그 컴포넌트 파괴로만 처리하고 성공한다).
bool IsLiveRegistered(World& world, ObjectHandle component) noexcept {
    if (world.IsPendingDestroy(component)) {
        return false;
    }

    auto registered = world.With<EffectComponent>(
        component, [](EffectComponent& effect) noexcept { return effect.IsRegistered(); });
    return registered && registered.Value();
}

} // namespace

Result<ObjectHandle> SpawnEffectAt(World& world, const SoftObjectRef<PlumeSystem>& system,
                                   const Transform& transform,
                                   const EffectSpawnOptions& options) noexcept {
    using Spawned = Result<ObjectHandle>;
    if (auto pool = CheckPoolMethod(options.poolMethod); !pool) {
        return Spawned::Failure(pool.Error());
    }

    // preCullCheck는 PU12 전까지 통과한다.
    if (!CanSpawnEffects(world)) {
        return Spawned::Success(ObjectHandle());
    }

    if (!transform.IsValid()) {
        return Spawned::Failure(ErrorCode::InvalidArgument);
    }

    auto actor = world.SpawnActorDeferred<EffectActor>(SpawnParams::At(transform));
    if (!actor) {
        return Spawned::Failure(actor.Error());
    }

    const ObjectHandle effectActor = actor.Value();
    auto fail = [&](ErrorCode error) noexcept {
        (void)world.DestroyActor(effectActor);
        return Spawned::Failure(error);
    };

    // Actor가 Constructed라 컴포넌트 등록은 FinishSpawning이 한다(spawn 변환이 root에 먼저
    // 들어간다).
    auto added = world.AddComponent<EffectComponent>(effectActor);
    if (!added) {
        return fail(added.Error());
    }

    const ObjectHandle component = added.Value();
    auto rooted = world.With<EffectActor>(effectActor, [&](EffectActor& value) noexcept {
        return value.SetRootComponent(component);
    });
    if (!rooted) {
        return fail(rooted.Error());
    }

    if (auto prepared = PrepareEffect(world, component, system, options); !prepared) {
        return fail(prepared.Error());
    }

    if (auto finished = world.FinishSpawning(effectActor); !finished) {
        return fail(finished.Error());
    }

    if (!IsLiveRegistered(world, component)) {
        return fail(ErrorCode::DependencyFailed);
    }

    if (auto activated = ActivateEffect(world, component, options); !activated) {
        return fail(activated.Error());
    }

    return Spawned::Success(component);
}

Result<ObjectHandle> SpawnEffectAttached(World& world, const SoftObjectRef<PlumeSystem>& system,
                                         ObjectHandle attachTo, StringView socket,
                                         const Transform& transform,
                                         EffectAttachLocation locationType,
                                         const EffectSpawnOptions& options) noexcept {
    using Spawned = Result<ObjectHandle>;
    if (auto pool = CheckPoolMethod(options.poolMethod); !pool) {
        return Spawned::Failure(pool.Error());
    }

    // 그릴 수 없는 환경은 인자를 보기 전에 끝낸다(PUD194 — 서버가 같은 호출을 그대로 쓴다).
    if (!CanSpawnEffects(world)) {
        return Spawned::Success(ObjectHandle());
    }

    // 파괴 대기 대상에 붙이면 정리 뒤 효과가 원점 근처로 튄다(죽어 가는 부모 — 8.24.2절 4).
    if (attachTo.IsNull() || !transform.IsValid() || world.IsPendingDestroy(attachTo)) {
        return Spawned::Failure(ErrorCode::InvalidArgument);
    }

    auto owner = world.With<SceneComponent>(
        attachTo, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
    if (!owner || owner.Value().IsNull() || world.IsPendingDestroy(owner.Value())) {
        return Spawned::Failure(ErrorCode::InvalidArgument);
    }

    auto placement = PlacementOf(world, attachTo, socket, transform, locationType);
    if (!placement) {
        return Spawned::Failure(placement.Error());
    }

    // UE NewObject → 값·부착 → RegisterComponentWithWorld 순서다(등록 hook이 붙은 자리를 본다).
    auto added = world.AddComponentDeferred<EffectComponent>(owner.Value());
    if (!added) {
        return Spawned::Failure(added.Error());
    }

    const ObjectHandle component = added.Value();
    auto fail = [&](ErrorCode error) noexcept {
        (void)world.DestroyComponent(component);
        return Spawned::Failure(error);
    };

    if (auto prepared = PrepareEffect(world, component, system, options); !prepared) {
        return fail(prepared.Error());
    }

    if (auto attached = AttachEffect(world, component, attachTo, socket, placement.Value());
        !attached) {
        return fail(attached.Error());
    }

    // 진행 실패는 World가 컴포넌트를 정리 대기로 둔다.
    if (auto finished = world.FinishAddingComponent(component); !finished) {
        return Spawned::Failure(finished.Error());
    }

    if (!IsLiveRegistered(world, component)) {
        return fail(ErrorCode::DependencyFailed);
    }

    if (auto activated = ActivateEffect(world, component, options); !activated) {
        return fail(activated.Error());
    }

    return Spawned::Success(component);
}

} // namespace rocks
