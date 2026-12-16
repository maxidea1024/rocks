// World 물리 장면 Subsystem(Docs/Design/PhysicsModule 2.1절, 7.1.1·7.1.4절).
#include "JoltPhysicsScene.h"
#include "PhysicsLog.h"

#include <Config/ConfigContext.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectHandle.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PhysicsWorldSubsystem)

namespace rocks {

namespace {

// 장면을 만드는 World 종류다(Inactive 제외 — 2.1절).
bool WantsPhysicsScene(const void* owner) noexcept {
    return static_cast<const World*>(owner)->Kind() != WorldKind::Inactive;
}

// step을 도는 World 종류다(Game·Tryout — 3.1절 PMD16).
bool SimulatesKind(WorldKind kind) noexcept {
    return kind == WorldKind::Game || kind == WorldKind::Tryout;
}

physics::JoltPhysicsScene& JoltScene(PhysicsScene& scene) noexcept {
    return static_cast<physics::JoltPhysicsScene&>(scene);
}

// 엔진 자리 PhysicsSimulate 콜백이다(고정 스텝마다 — 문맥의 delta가 고정 스텝 길이다, 3.1절).
Result<void> SimulateFixedStep(World&, const TickContext& context, void* user) noexcept {
    return static_cast<PhysicsWorldSubsystem*>(user)->SimulateStep(context.deltaSeconds,
                                                                   context.fixedStepCount);
}

// 엔진 자리 PhysicsResults 콜백이다(Physics 단계 끝, 프레임에 한 번 — 3.1·3.4절).
Result<void> ApplyFrameResults(World& world, const TickContext& context, void* user) noexcept {
    return static_cast<PhysicsWorldSubsystem*>(user)->ApplyResults(world, context.paused);
}

} // namespace

PhysicsWorldSubsystem::PhysicsWorldSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

PhysicsWorldSubsystem::~PhysicsWorldSubsystem() = default;

WorldSubsystemType PhysicsWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PhysicsWorldSubsystem>();
    type.name = "Physics";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PhysicsWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WantsPhysicsScene;
    return type;
}

Result<void> PhysicsWorldSubsystem::Initialize(World& world) noexcept {
    // 설정 문맥에 등록된 물리 설정을 쓰고, 없으면 기본값이다(CollisionSettings와 같은 방식).
    PhysicsSettings defaults;
    const PhysicsSettings* settings = &defaults;
    if (config::ConfigContext* context = world.Settings(); context != nullptr) {
        if (const void* registered = context->FindSettings(GeneratedType<PhysicsSettings>::Id());
            registered != nullptr) {
            settings = static_cast<const PhysicsSettings*>(registered);
        }
    }

    auto created = physics::JoltPhysicsScene::Create(allocator_, *settings, world.GcScheduler());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    if (auto plugged = world.SetPhysicsScene(created.Value().Get()); !plugged) {
        return plugged;
    }

    scene_ = UniquePtr<PhysicsScene>(Move(created.Value()));
    simulates_ = SimulatesKind(world.Kind());
    JoltScene(*scene_).SetSimulates(simulates_);
    // step·결과 반영은 Game·Tryout World만 건다(World는 종류로 거르지 않는다 — 3.1절 PMD16).
    if (simulates_) {
        auto staged = world.SetEngineStage(EngineStage::PhysicsSimulate, &SimulateFixedStep, this);
        if (staged) {
            staged = world.SetEngineStage(EngineStage::PhysicsResults, &ApplyFrameResults, this);
            if (!staged) {
                world.ClearEngineStage(EngineStage::PhysicsSimulate);
            }
        }

        if (!staged) {
            (void)world.SetPhysicsScene(nullptr);
            scene_.Reset();
            simulates_ = false;
            return staged;
        }
    }

    return Result<void>::Success();
}

void PhysicsWorldSubsystem::Deinitialize(World& world) noexcept {
    if (simulates_) {
        world.ClearEngineStage(EngineStage::PhysicsSimulate);
        world.ClearEngineStage(EngineStage::PhysicsResults);
    }

    if (scene_) {
        // 자기 장면이 꽂혀 있을 때만 뗀다.
        if (world.GetPhysicsScene() == scene_.Get()) {
            (void)world.SetPhysicsScene(nullptr);
        }

        scene_.Reset();
    }

    simulates_ = false;
}

Result<void> PhysicsWorldSubsystem::ApplyResults(World& world, bool paused) noexcept {
    if (!scene_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    physics::JoltPhysicsScene& scene = JoltScene(*scene_);
    // 이번 프레임의 고정 스텝이 끝났다(프레임 힘 — 7.1.17절).
    scene.EndFrame();
    stepsThisFrame_ = 0;
    // 끊김 통지를 자세 반영 전에 스텝 순서대로 낸다(UE OnSyncBodies — joint proxy를 당기며 끊김
    // 위임을 부르고 이동·깨움은 그 뒤, PhysicsModule 8.5절). 꺼낸 목록은 통지가 장면을 바꿔도
    // 그대로고, 앞 통지가 지운 constraint는 건너뛴다.
    for (const physics::ConstraintBrokenNotice& notice : scene.TakeBrokenConstraints()) {
        if (scene.HasConstraint(notice.constraint)) {
            notice.onBroken(world, notice.owner, notice.constraint);
        }
    }

    // 통지는 장면을 지우면 안 된다(8.5절 계약) — 어겼으면 크게 알리고 반영을 그만둔다.
    if (!scene_ || &JoltScene(*scene_) != &scene) {
        Log::Error(physics::LogPhysics,
                   "A constraint break notification destroyed the physics scene; the "
                   "rest of this frame's physics results were dropped");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto moved = scene.TakeMovedBodies();
    ErrorCode failure = moved ? ErrorCode::None : moved.Error();
    const Span<const physics::MovedBody> bodies =
        moved ? moved.Value() : Span<const physics::MovedBody>();
    // 결과를 받은 컴포넌트의 소유 Actor다(끝에 KillZ·월드 경계 판정 — WorldSettings 3.4.4절).
    Array<ObjectHandle> owners(allocator_);
    bool ownersComplete = true;
    auto noteOwner = [&](ObjectHandle owner) noexcept {
        if (!owner.IsNull() && ownersComplete && !owners.TryPushBack(owner)) {
            ownersComplete = false;
        }
    };
    for (const physics::MovedBody& body : bodies) {
        ObjectHandle owner;
        auto applied = world.With<PrimitiveComponent>(
            body.component, [&](PrimitiveComponent& primitive) noexcept {
                owner = primitive.GetOwner();
                return primitive.ApplyPhysicsTransform(body.location, body.rotation);
            });
        if (applied) {
            noteOwner(owner);
        }

        // 반영 중 다른 컴포넌트가 파괴될 수 있다 — 사라진 handle은 건너뛴다(3.4절 재진입). 이동
        // 실패만 첫 오류로 남긴다.
        const bool gone = !applied && (applied.Error() == ErrorCode::StaleHandle ||
                                       applied.Error() == ErrorCode::NotFound);
        if (!applied && !gone && failure == ErrorCode::None) {
            failure = applied.Error();
        }
    }

    // 자세 반영 뒤 깨움·잠듦 이벤트를 칸 번호 순으로 발행한다(UE OnSyncBodies — 이동 뒤
    // DispatchWakeEvents, 7.1.19절). 꺼낸 목록은 hook이 장면을 바꿔도 그대로다.
    for (const physics::WakeEvent& event : scene.TakeWakeEvents()) {
        (void)world.With<PrimitiveComponent>(event.component,
                                             [&](PrimitiveComponent& primitive) noexcept {
                                                 primitive.DispatchWakeEvents(event.awake);
                                             });
    }

    // 깨움 이벤트 뒤·hit 앞에 접촉 쌍 시작·끝을 스텝 순서대로 발행한다(5.4.1절 PH10 — 스텝 안은
    // 끝 → 시작). 꺼낸 목록은 hook이 장면을 바꿔도 그대로다.
    for (const PhysicsContactChange& change : scene.TakeContactChanges()) {
        PrimitiveComponent::DispatchPhysicsContactChange(world, change);
    }

    // 결과 반영 뒤 시뮬레이션 접촉 hit를 스텝 순서대로 발행한다(3.1절 (2), 7.1.12절). 결과 반영이
    // 실패해도 발행한다(쌓인 hit는 다음 프레임으로 미루지 않는다). 꺼낸 목록은 hook이 장면을 바꿔도
    // 그대로다.
    for (const PhysicsContactHit& hit : scene.TakeContactHits()) {
        PrimitiveComponent::DispatchPhysicsHit(world, hit);
    }

    // 맨 끝에 end physics 콜백을 등록 순서대로 부른다(UE TG_EndPhysics 컴포넌트 tick — 9.4절).
    // 복사한 목록을 돌아 콜백 안의 등록·해제는 다음 프레임부터다. hit hook이 장면을 지웠으면
    // 부르지 않는다. pause 중에는 부르지 않는다(UE EndPhysicsTickFunction bTickEvenWhenPaused 기본
    // 거짓).
    if (!paused && scene_ && &JoltScene(*scene_) == &scene &&
        !scene.EndPhysicsComponents().IsEmpty()) {
        Array<ObjectHandle> callbacks(allocator_);
        if (auto copied = callbacks.TryAppend(scene.EndPhysicsComponents()); !copied) {
            Log::Error(physics::LogPhysics,
                       "Physics end-of-frame callbacks were skipped this frame: copying the "
                       "callback list failed ({Error})",
                       ErrorCodeName(copied.Error()));
            if (failure == ErrorCode::None) {
                failure = copied.Error();
            }
        }

        for (const ObjectHandle component : callbacks) {
            ObjectHandle owner;
            auto called = world.With<PrimitiveComponent>(
                component, [&owner](PrimitiveComponent& primitive) noexcept {
                    primitive.OnEndPhysics();
                    // ragdoll은 여기서 루트 body를 따라간다(UE SyncComponentToRBPhysics 자리).
                    if (primitive.IsSimulatingPhysics()) {
                        owner = primitive.GetOwner();
                    }
                });
            if (called) {
                noteOwner(owner);
            }

            // 사라진 컴포넌트는 목록에서 지운다(장면이 그대로일 때만).
            if (!called &&
                (called.Error() == ErrorCode::StaleHandle ||
                 called.Error() == ErrorCode::NotFound) &&
                scene_ && &JoltScene(*scene_) == &scene) {
                (void)scene.SetEndPhysicsCallback(component, false);
            }
        }
    }

    // 결과 루프 밖에서 Actor마다 한 번 KillZ·월드 경계를 본다(UE PhysScene_Chaos.cpp:2708·
    // SyncComponentToRBPhysics — body·컴포넌트마다 부르지만 첫 판정이 파괴를 요청하면 다음 판정은
    // 거짓이라 결과가 같다). handle 순으로 정렬해 중복을 없앤다.
    if (!ownersComplete) {
        Log::Error(physics::LogPhysics,
                   "Some physics bodies were not checked against KillZ and the world bounds "
                   "this frame: the owner list could not grow");
        if (failure == ErrorCode::None) {
            failure = ErrorCode::OutOfMemory;
        }
    }

    algo::Sort(owners.View(), &ObjectHandleLess);
    for (usize index = 0; index < owners.Size(); ++index) {
        if (index > 0 && owners[index] == owners[index - 1]) {
            continue;
        }

        (void)world.With<Actor>(owners[index],
                                [](Actor& actor) noexcept { (void)actor.CheckStillInWorld(); });
    }

    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

Result<void> PhysicsWorldSubsystem::SimulateStep(double seconds, uint32 frameStepCount) noexcept {
    if (!scene_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!simulates_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!(seconds > 0.0) || !math::IsFinite(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이 step을 포함해 이번 프레임에 남은 스텝 수다(모르면 1 — 목표에 닿는다). 스텝 수를 모르는
    // 직접 호출은 세지 않는다(다음 Tick 프레임의 나눔을 틀지 않게).
    uint32 remaining = 1;
    if (frameStepCount > 0) {
        remaining = frameStepCount > stepsThisFrame_ ? frameStepCount - stepsThisFrame_ : 1;
        ++stepsThisFrame_;
    }
    return JoltScene(*scene_).Step(static_cast<float>(seconds), remaining);
}

} // namespace rocks
