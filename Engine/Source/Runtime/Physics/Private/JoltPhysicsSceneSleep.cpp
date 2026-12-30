// Jolt 장면의 잠듦·깨움 접점과 이벤트다(Docs/Design/PhysicsModule 2.7절·7.1.19절 — UE
// WakeInstance·PutInstanceToSleep, Chaos EWakeEventEntry·OnSyncBodies).
#include "JoltPhysicsScene.h"

#include "PhysicsLog.h"

#include <Core/Algorithms.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyLock.h>
// clang-format on

namespace rocks::physics {

void JoltPhysicsScene::CollectWakeTransitions() noexcept {
    transitionData_.Clear();
    transitionAwake_.Clear();
    if (const uint64 dropped = activations_.TakeTransitionsInto(transitionData_, transitionAwake_);
        dropped != 0) {
        Log::Warning(LogPhysics,
                     "Physics scene lost {Count} body wake or sleep notices; those wake events "
                     "were not reported",
                     dropped);
    }

    for (usize index = 0; index < transitionData_.Size(); ++index) {
        const JPH::uint64 userData = transitionData_[index];
        const PhysicsBodyHandle handle{UserDataIndex(userData), UserDataGeneration(userData)};
        // 지운 body·재사용 칸(세대가 다름)·Kinematic은 이벤트가 없다(Chaos Kinematic은 잠들지
        // 않는다).
        if (FindSlot(handle) == nullptr) {
            continue;
        }

        BodySlot& slot = slots_[handle.index];
        if (slot.motion != BodyMotion::Dynamic) {
            continue;
        }

        // 마지막 전이가 이긴다(Chaos 입자마다 값 하나).
        slot.wakeEvent = transitionAwake_[index] ? WakeTransition::Awake : WakeTransition::Sleep;
        if (!slot.queuedWakeEvent) {
            if (wakeEventBodies_.TryPushBack(handle)) {
                slot.queuedWakeEvent = true;
            } else {
                slot.wakeEvent = WakeTransition::None;
            }
        }
    }
}

Span<const WakeEvent> JoltPhysicsScene::TakeWakeEvents() noexcept {
    AssertNotStepping();
    CollectWakeTransitions();
    wakeEvents_.Clear();
    if (!wakeEvents_.TryReserve(wakeEventBodies_.Size())) {
        return Span<const WakeEvent>();
    }

    algo::Sort(wakeEventBodies_.View(),
               [](const PhysicsBodyHandle& a, const PhysicsBodyHandle& b) noexcept {
                   return a.index < b.index;
               });
    for (const PhysicsBodyHandle& handle : wakeEventBodies_) {
        if (FindSlot(handle) == nullptr) {
            continue;
        }

        BodySlot& slot = slots_[handle.index];
        slot.queuedWakeEvent = false;
        if (slot.wakeEvent != WakeTransition::None && slot.motion == BodyMotion::Dynamic) {
            (void)wakeEvents_.TryPushBack(
                WakeEvent{slot.component, slot.wakeEvent == WakeTransition::Awake});
        }

        slot.wakeEvent = WakeTransition::None;
    }

    wakeEventBodies_.Clear();
    return wakeEvents_.View();
}

Result<void> JoltPhysicsScene::SetEndPhysicsCallback(ObjectHandle component,
                                                     bool enabled) noexcept {
    if (component.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 등록 순서를 지킨다(결정적 — 9.4절). 수는 래그돌 컴포넌트 수라 선형 탐색이다.
    for (usize at = 0; at < endPhysics_.Size(); ++at) {
        if (endPhysics_[at] == component) {
            if (!enabled) {
                (void)endPhysics_.TryRemoveAt(at);
            }

            return Result<void>::Success();
        }
    }

    return enabled ? endPhysics_.TryPushBack(component) : Result<void>::Success();
}

Result<void> JoltPhysicsScene::MarkDeferredKinematicUpdate(ObjectHandle component,
                                                           TeleportMode teleport,
                                                           bool needsSkinning) noexcept {
    if (component.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 표시 순서를 지킨다(결정적 — 9.9.6절). 수는 미룬 skeletal 컴포넌트 수라 선형 탐색이다.
    for (DeferredKinematicUpdate& update : deferredKinematics_) {
        if (update.component == component) {
            // UE MarkForPreSimKinematicUpdate: None만 TeleportPhysics로 올린다(ResetPhysics는
            // 올리지 않고, 먼저 표시한 ResetPhysics는 그대로다).
            if (update.teleport == TeleportMode::None &&
                teleport == TeleportMode::TeleportPhysics) {
                update.teleport = TeleportMode::TeleportPhysics;
            }

            update.needsSkinning = update.needsSkinning || needsSkinning;
            return Result<void>::Success();
        }
    }

    return deferredKinematics_.TryPushBack(
        DeferredKinematicUpdate{component, teleport, needsSkinning});
}

void JoltPhysicsScene::ClearDeferredKinematicUpdate(ObjectHandle component) noexcept {
    for (usize at = 0; at < deferredKinematics_.Size(); ++at) {
        if (deferredKinematics_[at].component == component) {
            (void)deferredKinematics_.TryRemoveAt(at);
            return;
        }
    }
}

bool JoltPhysicsScene::HasDeferredKinematicUpdate(ObjectHandle component) const noexcept {
    for (const DeferredKinematicUpdate& update : deferredKinematics_) {
        if (update.component == component) {
            return true;
        }
    }

    return false;
}

Span<const DeferredKinematicUpdate> JoltPhysicsScene::TakeDeferredKinematicUpdates() noexcept {
    // 두 버퍼를 바꿔 쥐어 표시 쪽이 지난 용량을 다시 쓴다.
    Array<DeferredKinematicUpdate> previous = Move(takenKinematics_);
    takenKinematics_ = Move(deferredKinematics_);
    deferredKinematics_ = Move(previous);
    deferredKinematics_.Clear();
    return takenKinematics_.View();
}

void JoltPhysicsScene::SetBodyAwake(PhysicsBodyHandle handle, bool awake) noexcept {
    AssertNotStepping();
    if (FindSlot(handle) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[handle.index];
    // Dynamic에만 효력이 있다(UE IsDynamic && !IsKinematic — BodyInstance.cpp:3598-3614). 물리
    // 끈 body는 broadphase 밖이라 무시한다(9.9.5절 — 다시 켜면 Dynamic은 깨어난다).
    if (slot.motion != BodyMotion::Dynamic || slot.physicsDisabled) {
        return;
    }

    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (awake) {
        // 이벤트 없이 깨우고 쌓인 이벤트를 지운다(UE WakeUp_AssumesLocked의 ClearEvents).
        WithoutWakeEvents(slot, true, [&]() noexcept { bodies.ActivateBody(slot.body); });
        return;
    }

    // 이벤트 없이 재운다(쌓인 이벤트는 둔다 — UE PutToSleep_AssumesLocked). Jolt 비활성화가
    // 속도를 0으로 둔다(BodyManager.cpp:565-567). 쌓인 충격량·힘은 버린다(Chaos가 dynamics 표지를
    // 지운다 — ParticleHandle.h:3762-3766).
    WithoutWakeEvents(slot, false, [&]() noexcept { bodies.DeactivateBody(slot.body); });
    DropPendingImpulse(slot);
    JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
    if (lock.Succeeded() && lock.GetBody().IsDynamic()) {
        lock.GetBody().ResetForce();
        lock.GetBody().ResetTorque();
    }
}

Result<void> JoltPhysicsScene::SetBodyPhysicsDisabled(PhysicsBodyHandle handle,
                                                      bool disabled) noexcept {
    AssertNotStepping();
    if (FindSlot(handle) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[handle.index];
    if (slot.physicsDisabled == disabled) {
        return Result<void>::Success();
    }

    // Static은 끄지 않는다(UE SetPhysicsDisabled는 rigid body만 — BodyInstance.cpp:4181,
    // IsRigidBody = !IsStatic). 충돌·질의에 그대로 남는다.
    if (disabled && slot.motion == BodyMotion::Static) {
        return Result<void>::Success();
    }

    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (disabled) {
        // broadphase에서 빼면 충돌·질의·overlap에 나오지 않고 시뮬레이션하지 않는다(Chaos
        // DisableParticle — acceleration structure·island에서 뺀다). 빼면서 Jolt가 비활성화해
        // 속도를 0으로 두므로 Dynamic 속도는 되돌린다(Chaos는 끈 입자의 속도를 두어 다시 켜면 그
        // 속도로 움직인다). 비활성화는 잠듦 이벤트가 아니다.
        const JPH::Vec3 linear = bodies.GetLinearVelocity(slot.body);
        const JPH::Vec3 angular = bodies.GetAngularVelocity(slot.body);
        JPH::AABox bounds = bodies.GetTransformedShape(slot.body).GetWorldSpaceBounds();
        bounds.ExpandBy(
            JPH::Vec3::sReplicate(system_.GetPhysicsSettings().mSpeculativeContactDistance));
        const JPH::ObjectLayer layer = bodies.GetObjectLayer(slot.body);
        WithoutWakeEvents(slot, false, [&]() noexcept { bodies.RemoveBody(slot.body); });
        // 끈 body와 닿을 수 있는 body를 깨운다(Chaos RemoveParticle이 그 island를 깨운다 —
        // IslandManager.cpp:979, 얹힌 body가 공중에 잠든 채 남지 않게). 끈 body와 충돌하는 층만
        // 찾는다(충돌하지 않는 이웃은 island가 아니다). 뺀 뒤라 끈 body는 찾지 않는다. 깨움
        // 이벤트는 깨어난 body의 것이다.
        const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter(objectVsBroadPhase_, layer);
        const JPH::DefaultObjectLayerFilter objectFilter(layerPairs_, layer);
        bodies.ActivateBodiesInAABox(bounds, broadPhaseFilter, objectFilter);
        // 대기 충격량·프레임 힘·kinematic 목표를 버린다(Chaos가 끈 입자를 적분하지 않고 움직이는
        // kinematic 표지를 지운다).
        DropPendingImpulse(slot);
        slot.hasTarget = false;
        slot.movedLastStep = false;
        {
            JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
            if (lock.Succeeded() && lock.GetBody().IsDynamic()) {
                JPH::Body& body = lock.GetBody();
                body.ResetForce();
                body.ResetTorque();
                body.GetMotionProperties()->SetLinearVelocity(linear);
                body.GetMotionProperties()->SetAngularVelocity(angular);
            }
        }

        slot.physicsDisabled = true;
        SyncBodyJoints(handle, true);
        return Result<void>::Success();
    }

    // broadphase에 다시 넣고 Dynamic이면 깨운다(Chaos EnableParticle — island에 넣는다). 깨움
    // 이벤트는 없다. 깨어난 body가 구속·접촉으로 상대를 깨운다(Jolt island).
    slot.physicsDisabled = false;
    bodies.AddBody(slot.body, JPH::EActivation::DontActivate);
    if (slot.motion == BodyMotion::Dynamic) {
        WithoutWakeEvents(slot, false, [&]() noexcept { bodies.ActivateBody(slot.body); });
    }

    SyncBodyJoints(handle, false);
    return Result<void>::Success();
}

Result<bool> JoltPhysicsScene::IsBodyPhysicsDisabled(PhysicsBodyHandle handle) const noexcept {
    if (FindSlot(handle) == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    return Result<bool>::Success(slots_[handle.index].physicsDisabled);
}

} // namespace rocks::physics
