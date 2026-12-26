#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Physics/PhysicsSpringComponent.generated.h>
#include <World/Physics/PhysicsSpringComponent.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// ray 스프링 컴포넌트다(Docs/Design/EngineRuntime 36.3절 — UE PhysicsSpring.cpp).
namespace rocks {

PhysicsSpringComponent::PhysicsSpringComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), childrenScratch_(allocator) {
    // UE TG_PostPhysics(PhysicsSpring 생성자).
    TickSettings& tick = PrimaryTick();
    tick.tick = true;
    tick.phase = TickPhase::PostPhysics;
}

Result<void> PhysicsSpringComponent::SetSpringStiffness(float stiffness) noexcept {
    if (!math::IsFinite(stiffness)) {
        return component_checks::Invalid();
    }

    return AssignSpringStiffness(stiffness);
}

Result<void> PhysicsSpringComponent::SetSpringDamping(float damping) noexcept {
    if (!math::IsFinite(damping)) {
        return component_checks::Invalid();
    }

    return AssignSpringDamping(damping);
}

Result<void> PhysicsSpringComponent::SetSpringLengthAtRest(float length) noexcept {
    if (!component_checks::AtLeast(length, MinSpringLength)) {
        return component_checks::Invalid();
    }

    return AssignSpringLengthAtRest(length);
}

Result<void> PhysicsSpringComponent::SetSpringRadius(float radius) noexcept {
    if (!component_checks::AtLeast(radius, MinSpringLength)) {
        return component_checks::Invalid();
    }

    return AssignSpringRadius(radius);
}

Vec3d PhysicsSpringComponent::GetSpringDirection() const noexcept {
    return WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
}

Vec3d PhysicsSpringComponent::SpringPositionFromLength(double length) const noexcept {
    return WorldLocation() + GetSpringDirection() * length;
}

Vec3d PhysicsSpringComponent::GetSpringRestingPoint() const noexcept {
    return SpringPositionFromLength(static_cast<double>(springLengthAtRest_));
}

Vec3d PhysicsSpringComponent::GetSpringCurrentEndPoint() const noexcept {
    return springCompression_ == 0.0f ? GetSpringRestingPoint() : currentEndPoint_;
}

float PhysicsSpringComponent::GetNormalizedCompressionScalar() const noexcept {
    return math::Clamp(springCompression_ / springLengthAtRest_, 0.0f, 1.0f);
}

void PhysicsSpringComponent::OnTick(const TickContext& context) noexcept {
    const ObjectHandle parent = Parent();
    if (!IsEnabled() || parent.IsNull()) {
        return;
    }

    // UE Cast<UPrimitiveComponent>(GetAttachParent()): 부모가 Primitive가 아니면 아무것도 하지
    // 않는다. 질량은 닿았을 때만 읽는다(UE — 시뮬레이션하지 않는 부모의 질량 경고를 매 Tick 내지
    // 않는다).
    if (!GetWorld().With<PrimitiveComponent>(parent, [](PrimitiveComponent&) noexcept {})) {
        return;
    }

    const World& world = GetWorld();
    const Vec3d start = WorldLocation();
    const Vec3d end = GetSpringRestingPoint();
    // UE GetSpringCollision: 길이가 거의 0이면 쓸지 않는다. 질의는 complex 형상과 판정한다(UE
    // FCollisionQueryParams bTraceComplex 참).
    double time = 1.0;
    bool collided = false;
    if ((end - start).LengthSquared() > math::SmallNumber<double> * math::SmallNumber<double>) {
        const ObjectHandle self[] = {GetOwner()};
        QueryParams params;
        params.traceComplex = true;
        if (ignoreSelf_) {
            params.ignoreActors = self;
        }

        HitResult hit;
        if (ShapeTraceFirst(world, start, end, Quatd::Identity(),
                            CollisionShape::Sphere(static_cast<double>(springRadius_)),
                            QueryFilter::ByChannel(springChannel_), params, hit) &&
            !hit.component.IsNull()) {
            collided = true;
            time = hit.time;
        }
    }

    currentEndPoint_ = start + (end - start) * time;
    if (collided) {
        // UE ComputeNewSpringCompressionAndForce. dt가 0이면 damping 항을 0으로 둔다(36.8절 2항).
        const float newCompression = static_cast<float>((currentEndPoint_ - end).Length());
        const double dt = context.deltaSeconds;
        const double compressionSpeed =
            dt > 0.0 ? static_cast<double>(newCompression - springCompression_) / dt : 0.0;
        const Vec3d force =
            GetSpringDirection() *
            (-static_cast<double>(springStiffness_) * static_cast<double>(newCompression) -
             static_cast<double>(springDamping_) * compressionSpeed);
        (void)GetWorld().With<PrimitiveComponent>(parent, [&](PrimitiveComponent& base) noexcept {
            base.AddForceAtLocation(force * static_cast<double>(base.GetMass()), start);
        });
        springCompression_ = newCompression;
    } else {
        // 36.8절 1항: 닿지 않으면 압축을 되돌린다(UE는 마지막 값을 남긴다).
        springCompression_ = 0.0f;
    }

    // UE UpdateAttachedPosition: 자식을 모두 끝점으로 옮긴다(회전은 그대로). 옮김의 overlap
    // 알림이 자식 목록을 바꿀 수 있으므로 복사본으로 돈다(SceneComponent::UpdateChildOverlaps와
    // 같다). 복사 할당이 실패하면 handle을 하나씩 다시 읽는다.
    const Vec3d endPoint = GetSpringCurrentEndPoint();
    const auto moveChild = [&](ObjectHandle child) noexcept {
        (void)GetWorld().With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
            if (scene.IsMovedByServer()) {
                return; // 서버의 용수철이 정한 자리가 온다
            }

            (void)scene.SetWorldLocationAndRotation(endPoint, scene.WorldQuaternion());
        });
    };
    childrenScratch_.Clear();
    if (childrenScratch_.TryAppend(Children())) {
        for (const ObjectHandle child : childrenScratch_) {
            moveChild(child);
        }

        childrenScratch_.Clear();
        return;
    }

    for (usize index = 0; index < Children().Size(); ++index) {
        moveChild(Children()[index]);
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> PhysicsSpringComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<PhysicsSpringComponent>;
    if (field == Type::NotifyId<&PhysicsSpringComponent::springLengthAtRest_>()) {
        return AssignSpringLengthAtRest(math::Max(springLengthAtRest_, MinSpringLength));
    }

    if (field == Type::NotifyId<&PhysicsSpringComponent::springRadius_>()) {
        return AssignSpringRadius(math::Max(springRadius_, MinSpringLength));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
