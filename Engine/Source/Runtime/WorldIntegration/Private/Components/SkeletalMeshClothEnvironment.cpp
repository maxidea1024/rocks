#include <Cloth/ClothEnvironmentCollision.h>
#include <Collision/CollisionShape.h>
#include <Core/Math/MathUtility.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshClothInstance.h"
#include "SkeletalMeshClothSettings.h"

// 천 환경 충돌 모으기다(Docs/Design/ClothSimulation 13.4.7절 — UE
// SkeletalMeshComponentPhysics.cpp:3301–3316, EnvironmentalCollisions.cpp:19–110). body 하나를
// 외부 목록에 붙이는 일은 Cloth AppendClothEnvironmentCollision(11.7.7절)이 한다.
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClothEnvironment{"WorldIntegration.SkeletalMeshCloth"};

// 컴포넌트 → 월드다(천 문맥 componentToWorld와 같은 식 — 13.3.6절).
Transform ClothEnvironmentComponentToWorld(const SceneComponent& component) noexcept {
    return Transform(component.WorldQuaternion(), component.WorldLocation(),
                     component.WorldScale3D());
}

// 형상 컴포넌트면 shape를 그 원소 하나(scale 전 cm, 원소 transform 항등 — UE ShapeBodySetup)로
// 채우고 참이다. 형상 컴포넌트가 아니면 거짓이다. 오류: 할당 실패.
Result<bool> ClothEnvironmentShapeElement(World& world, ObjectHandle component,
                                          SimpleCollision& shape) noexcept {
    shape.spheres.Clear();
    shape.boxes.Clear();
    shape.capsules.Clear();
    Result<void> pushed = Result<void>::Success();
    // UE BoxComponent UpdateBodySetup: 원소 크기 = 반폭 × 2.
    if (world.With<BoxComponent>(component, [&](BoxComponent& box) noexcept {
            CollisionBox element;
            element.size = box.UnscaledBoxExtent() * 2.0;
            pushed = shape.boxes.TryPushBack(element);
        })) {
        return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
    }

    if (world.With<SphereComponent>(component, [&](SphereComponent& sphere) noexcept {
            CollisionSphere element;
            element.radius = sphere.UnscaledSphereRadius();
            pushed = shape.spheres.TryPushBack(element);
        })) {
        return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
    }

    // UE CapsuleComponent.cpp:199–205: 길이 = 2 × max(반높이 − 반경, 0).
    if (world.With<CapsuleComponent>(component, [&](CapsuleComponent& capsule) noexcept {
            CollisionCapsule element;
            element.radius = capsule.UnscaledCapsuleRadius();
            element.length =
                2.0f * math::Max(capsule.UnscaledCapsuleHalfHeight() - element.radius, 0.0f);
            pushed = shape.capsules.TryPushBack(element);
        })) {
        return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(false);
}

} // namespace

void SkeletalMeshComponent::AppendClothEnvironmentCollisions() noexcept {
    // UE ProcessClothCollisionWithEnvironment: 편집 World에서는 하지 않는다(IsGameWorld).
    World& world = GetWorld();
    if (!collideWithEnvironment_ || !clothInstance_ ||
        (world.Kind() != WorldKind::Game && world.Kind() != WorldKind::Tryout)) {
        return;
    }

    namespace settings = skeletal_mesh_cloth_settings;
    ClothEnvironmentSettings environment;
    environment.padding = settings::EnvironmentPaddingVar.Get();
    environment.thickness = settings::EnvironmentThicknessVar.Get();
    environment.maxShapes = settings::EnvironmentMaxShapesVar.Get();

    // 질의: 천 bounds를 padding만큼 키운 상자, WorldStatic object type, 단순 질의(UE :41–50).
    const ComponentBounds& bounds = Bounds();
    const double padding = static_cast<double>(environment.padding);
    const Vec3d halfExtent = bounds.boxExtent + Vec3d(padding, padding, padding);
    // 비유한·음수 반폭 상자는 질의하지 않는다(설정 계약 — UE ini는 검사하지 않는다).
    if (!(halfExtent.x >= 0.0 && halfExtent.y >= 0.0 && halfExtent.z >= 0.0) ||
        !halfExtent.IsFinite()) {
        return;
    }

    Array<OverlapResult>& overlaps = clothInstance_->EnvironmentOverlaps();
    auto queried = OverlapAll(
        world, bounds.origin, Quatd::Identity(), CollisionShape::Box(halfExtent),
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic)),
        QueryParams{}, overlaps);
    if (!queried) {
        Log::Warning(LogSkeletalMeshClothEnvironment,
                     "Skeletal mesh component #{Slot} could not query cloth environment "
                     "collisions: {Error}",
                     Handle().slot, ErrorCodeName(queried.Error()));
        return;
    }

    const Transform clothToWorld = ClothEnvironmentComponentToWorld(*this);
    ClothCollisionData& external = clothInstance_->ExternalCollisions();
    SimpleCollision shape(clothData_.GetAllocator());
    for (const OverlapResult& overlap : overlaps) {
        // 여러 body 컴포넌트의 body는 CX7c2b다(13.4.8절).
        if (overlap.item != NoBodyIndex) {
            continue;
        }

        // WorldStatic, 자기 body 있음(UE IsValidBodyInstance). weld는 CX7c2b다.
        bool eligible = false;
        ClothEnvironmentBody body;
        (void)world.With<PrimitiveComponent>(
            overlap.component, [&](PrimitiveComponent& primitive) noexcept {
                auto resolved = primitive.TryResolveCollision();
                eligible = resolved &&
                           resolved.Value().objectType == CollisionChannel::WorldStatic &&
                           !primitive.IsWelded() && !primitive.BodyHandle().IsNull();
                body.componentToWorld = ClothEnvironmentComponentToWorld(primitive);
            });
        if (!eligible) {
            continue;
        }

        // 정적 메시는 로드 사본의 천 몫(CXD43), 형상 컴포넌트는 임시 원소 하나다.
        SharedPtr<const StaticMeshClothEnvironment> meshEnvironment;
        if (world.With<StaticMeshComponent>(
                overlap.component, [&](StaticMeshComponent& mesh) noexcept {
                    if (mesh.HasLoadedMeshInfo()) {
                        meshEnvironment = mesh.LoadedMeshInfo().clothEnvironment;
                        body.complexity = mesh.LoadedMeshInfo().complexity;
                    }
                })) {
            if (!meshEnvironment) {
                continue;
            }

            body.geometry = &meshEnvironment->geometry;
            body.convexes = meshEnvironment->convexes.View();
            body.triangleMeshCount = meshEnvironment->triangleMeshCount;
        } else {
            auto filled = ClothEnvironmentShapeElement(world, overlap.component, shape);
            if (!filled) {
                Log::Warning(LogSkeletalMeshClothEnvironment,
                             "Skeletal mesh component #{Slot} could not add cloth environment "
                             "collision from component #{Source}: {Error}",
                             Handle().slot, overlap.component.slot, ErrorCodeName(filled.Error()));
                continue;
            }

            if (!filled.Value()) {
                continue;
            }

            body.geometry = &shape;
        }

        if (auto appended =
                AppendClothEnvironmentCollision(body, clothToWorld, environment, external);
            !appended) {
            Log::Warning(LogSkeletalMeshClothEnvironment,
                         "Skeletal mesh component #{Slot} could not add cloth environment "
                         "collision from component #{Source}: {Error}",
                         Handle().slot, overlap.component.slot, ErrorCodeName(appended.Error()));
        }
    }
}

} // namespace rocks
