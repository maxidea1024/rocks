#include <Cloth/ClothEnvironmentCollision.h>
#include <Collision/CollisionShape.h>
#include <Core/Assert.h>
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
#include <World/Primitives/PrimitiveComponent.h>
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

// 천 환경 충돌 모으기다(Docs/Design/ClothSimulation 13.4.7절·13.4.8절 weld — UE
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

// 이번 모으기에서 이미 다룬 body인가(CXD44).
bool ClothEnvironmentHandledBody(const Array<PhysicsBodyHandle>& handled,
                                 PhysicsBodyHandle body) noexcept {
    for (const PhysicsBodyHandle candidate : handled) {
        if (candidate == body) {
            return true;
        }
    }

    return false;
}

// 부분 컴포넌트 하나의 형상 입력을 parts 끝에 더한다(13.4.7절 5 — 정적 메시 천 몫, 형상 컴포넌트
// 원소 하나). shapes[shapeCount]를 형상 원소 사본으로 쓴다(호출자가 부분 수만큼 미리 채운다 —
// parts가 그 주소를 든다). 지원하지 않는 종류·사본 없는 정적 메시면 거짓이다(body 전체를 건너뛴다
// — 13.4.8절). 오류: 할당 실패.
Result<bool> AppendClothEnvironmentPart(World& world, ObjectHandle component,
                                        Array<ClothEnvironmentBody>& parts,
                                        Array<SimpleCollision>& shapes,
                                        usize& shapeCount) noexcept {
    ClothEnvironmentBody part;
    (void)world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        part.componentToWorld = ClothEnvironmentComponentToWorld(scene);
    });
    bool meshPart = false;
    if (world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
            if (!mesh.HasLoadedMeshInfo() || !mesh.LoadedMeshInfo().clothEnvironment) {
                return;
            }

            // 사본은 컴포넌트가 들고 있다(이 모으기 동안 바뀌지 않는다).
            const StaticMeshLoadInfo& info = mesh.LoadedMeshInfo();
            const StaticMeshClothEnvironment& environment = *info.clothEnvironment;
            part.geometry = &environment.geometry;
            part.convexes = environment.convexes.View();
            part.triangleMeshCount = environment.triangleMeshCount;
            part.complexity = info.complexity;
            meshPart = true;
        })) {
        if (!meshPart) {
            return Result<bool>::Success(false);
        }
    } else {
        ROCKS_ASSERT(shapeCount < shapes.Size());
        SimpleCollision& shape = shapes[shapeCount];
        auto filled = ClothEnvironmentShapeElement(world, component, shape);
        if (!filled) {
            return Result<bool>::Failure(filled.Error());
        }

        if (!filled.Value()) {
            return Result<bool>::Success(false);
        }

        ++shapeCount;
        part.geometry = &shape;
    }

    if (auto pushed = parts.TryPushBack(part); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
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
    Array<PhysicsBodyHandle>& handled = clothInstance_->EnvironmentBodies();
    Array<ObjectHandle>& partComponents = clothInstance_->EnvironmentPartComponents();
    Array<ClothEnvironmentBody>& parts = clothInstance_->EnvironmentParts();
    Array<SimpleCollision>& shapes = clothInstance_->EnvironmentShapes();
    handled.Clear();
    auto warn = [&](ObjectHandle source, ErrorCode error) noexcept {
        Log::Warning(LogSkeletalMeshClothEnvironment,
                     "Skeletal mesh component #{Slot} could not add cloth environment "
                     "collision from component #{Source}: {Error}",
                     Handle().slot, source.slot, ErrorCodeName(error));
    };
    for (const OverlapResult& overlap : overlaps) {
        // 여러 body 컴포넌트의 body는 CX7c2b2다(13.4.9절).
        if (overlap.item != NoBodyIndex) {
            continue;
        }

        // 뿌리 정하기(13.4.8절): weld면 뿌리·weld body, 아니면 자기·자기 body(UE
        // GetPhysicsActorWeldRoot).
        ObjectHandle root;
        PhysicsBodyHandle body;
        (void)world.With<PrimitiveComponent>(
            overlap.component, [&](PrimitiveComponent& primitive) noexcept {
                root = primitive.IsWelded() ? primitive.WeldRoot() : overlap.component;
                body = primitive.PhysicsBody();
            });
        if (body.IsNull() || ClothEnvironmentHandledBody(handled, body)) {
            continue;
        }

        if (auto pushed = handled.TryPushBack(body); !pushed) {
            warn(overlap.component, pushed.Error());
            continue;
        }

        // 뿌리 object type이 WorldStatic(UE 뿌리 값)이고 뿌리 자기 body가 그 body다(뼈 body weld는
        // CX7c2b2). 부분은 뿌리 → weld 부분 트리 차례다.
        bool eligible = false;
        Result<void> collected = Result<void>::Success();
        partComponents.Clear();
        (void)world.With<PrimitiveComponent>(root, [&](PrimitiveComponent& primitive) noexcept {
            auto resolved = primitive.TryResolveCollision();
            eligible = resolved && resolved.Value().objectType == CollisionChannel::WorldStatic &&
                       primitive.BodyHandle() == body;
            if (eligible) {
                collected = partComponents.TryPushBack(root);
                if (collected) {
                    collected = primitive.CollectWeldedParts(body, partComponents);
                }
            }
        });
        if (!collected) {
            warn(overlap.component, collected.Error());
            continue;
        }

        if (!eligible) {
            continue;
        }

        // 형상 원소 사본 칸을 부분 수만큼 먼저 채운다(부분 입력이 그 주소를 든다).
        Result<void> prepared = shapes.TryReserve(partComponents.Size());
        while (prepared && shapes.Size() < partComponents.Size()) {
            auto emplaced = shapes.TryEmplaceBack(shapes.GetAllocator());
            prepared = emplaced ? Result<void>::Success() : Result<void>::Failure(emplaced.Error());
        }

        if (!prepared) {
            warn(overlap.component, prepared.Error());
            continue;
        }

        parts.Clear();
        usize shapeCount = 0;
        bool supported = true;
        for (const ObjectHandle component : partComponents) {
            auto added = AppendClothEnvironmentPart(world, component, parts, shapes, shapeCount);
            if (!added) {
                warn(overlap.component, added.Error());
            }

            if (!added || !added.Value()) {
                supported = false;
                break;
            }
        }

        if (!supported) {
            continue;
        }

        if (auto appended =
                AppendClothEnvironmentCollision(parts.View(), clothToWorld, environment, external);
            !appended) {
            warn(overlap.component, appended.Error());
        }
    }
}

} // namespace rocks
