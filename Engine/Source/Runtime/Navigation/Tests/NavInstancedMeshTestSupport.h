#pragma once

// 정적 메시와 인스턴스 정적 메시를 놓는 navmesh 시험 도우미다(Docs/Design/Navigation 13.7절).
#include "NavLevelAttachFixture.h"
#include "NavStreamedLevelFixture.h"

#include <Core/Math/Rotator.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::nav_instanced_mesh {

using nav_level_attach_fixture::AttachFixture;

inline constexpr AssetId CubeAsset{Guid{0x4E41564D45534800ull, 1}};
// 상자 충돌의 반 크기(cm)다. 기본 agent(높이 144, 반경 34)가 오르지 못하는 높이다.
inline constexpr double CubeHalf = 100.0;

// 상자 충돌이 있는 정육면체 메시의 로드 정보다. 컴포넌트마다 다시 쓴다.
struct CubeMesh {
    explicit CubeMesh(AttachFixture& fixture) noexcept : info(fixture.allocator) {
        if (!RegisterWorldIntegrationTypes(fixture.modules)) {
            return;
        }

        ObjectRegistry registry(fixture.allocator, fixture.types, {0x4E41564Dull, 1});
        {
            auto made =
                registry.NewObject<StaticMesh>(registry.OwnerAccess(), TypeIdOf<StaticMesh>());
            if (made) {
                auto borrow = registry.ResolveForWrite<StaticMesh>(registry.OwnerAccess(),
                                                                   made.Value().Handle());
                auto mesh =
                    borrow ? borrow.Value().Get() : Result<StaticMesh*>::Failure(borrow.Error());
                ready = mesh && Fill(*mesh.Value());
            }
        }

        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    bool Fill(StaticMesh& mesh) noexcept {
        mesh.renderData.box.min = Vec3d(-CubeHalf, -CubeHalf, -CubeHalf);
        mesh.renderData.box.max = Vec3d(CubeHalf, CubeHalf, CubeHalf);
        mesh.renderData.sphereRadius = CubeHalf;
        CollisionBox box;
        box.size = Vec3d(CubeHalf, CubeHalf, CubeHalf) * 2.0;
        return mesh.simpleCollision.boxes.TryPushBack(box).IsOk() &&
               ReadStaticMeshLoadInfo(mesh, nullptr, info).IsOk();
    }

    // 메시를 정한다. 로드 정보는 아직 넣지 않는다.
    static bool Assign(StaticMeshComponent& component, Allocator& allocator) noexcept {
        SoftObjectRef<StaticMesh> reference(allocator);
        return reference.TryAssign(CubeAsset, {}).IsOk() &&
               component.SetStaticMesh(reference).IsOk();
    }

    StaticMeshLoadInfo info;
    bool ready = false;
};

inline Transform Place(const Vec3d& location, double yaw = 0.0,
                       const Vec3d& scale = Vec3d::One()) noexcept {
    return Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), location, scale);
}

// at에 정적 메시 Actor를 놓고 메시를 읽기 전으로 둔다. 그 컴포넌트다(실패면 빈 handle). 시작한
// 게임의 Static 컴포넌트는 메시를 바꿀 수 없으므로 Spawn을 끝내기 전에 정한다.
inline ObjectHandle AddUnloadedMesh(AttachFixture& fixture, const Transform& at,
                                    ObjectHandle level = {}) noexcept {
    auto actor = fixture.world->SpawnActorDeferred<StaticMeshActor>(SpawnParams::At(at, level));
    if (!actor) {
        return {};
    }

    auto root = fixture.world->With<Actor>(
        actor.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return {};
    }

    auto assigned = fixture.world->With<StaticMeshComponent>(
        root.Value(), [&](StaticMeshComponent& component) noexcept {
            return CubeMesh::Assign(component, fixture.allocator);
        });
    return assigned && assigned.Value() && fixture.world->FinishSpawning(actor.Value())
               ? root.Value()
               : ObjectHandle{};
}

// 등록한 컴포넌트에 읽은 메시를 넣는다. loader의 준비 통지가 하는 일이다.
inline bool LoadMesh(AttachFixture& fixture, ObjectHandle component,
                     const CubeMesh& mesh) noexcept {
    auto applied = fixture.world->With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept {
            return value.ApplyLoadedMeshInfo(CubeAsset, mesh.info).IsOk();
        });
    return applied && applied.Value();
}

// at에 정적 메시 Actor를 놓는다. 그 컴포넌트다(실패면 빈 handle).
inline ObjectHandle AddMesh(AttachFixture& fixture, const CubeMesh& mesh, const Transform& at,
                            ObjectHandle level = {}) noexcept {
    const ObjectHandle component = AddUnloadedMesh(fixture, at, level);
    return !component.IsNull() && LoadMesh(fixture, component, mesh) ? component : ObjectHandle{};
}

// 인스턴스 메시 컴포넌트를 at에 놓는다. mesh가 null이면 메시를 읽지 않은 채다(실패면 빈 handle).
inline ObjectHandle AddInstanced(AttachFixture& fixture, const CubeMesh* mesh, const Transform& at,
                                 Span<const Transform> instances,
                                 ObjectHandle level = {}) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = fixture.world->SpawnActor<Actor>(params);
    if (!actor) {
        return {};
    }

    auto added = fixture.world->AddComponent<InstancedStaticMeshComponent>(actor.Value());
    if (!added) {
        return {};
    }

    // 인스턴스를 먼저 넣는다. 메시 적용의 알림이 마지막 상태를 본다.
    auto placed = fixture.world->With<InstancedStaticMeshComponent>(
        added.Value(), [&](InstancedStaticMeshComponent& component) noexcept {
            return component.SetRelativeTransform(at).IsOk() &&
                   component.AddInstances(instances).IsOk() &&
                   CubeMesh::Assign(component, fixture.allocator) &&
                   (mesh == nullptr || component.ApplyLoadedMeshInfo(CubeAsset, mesh->info).IsOk());
        });
    return placed && placed.Value() ? added.Value() : ObjectHandle{};
}

// point의 바닥에 agent 0의 navmesh가 있는지다.
inline bool HasNav(AttachFixture& fixture, const Vec3d& point) noexcept {
    return nav_streamed_level_fixture::HasFloorAt(fixture.Navigation(),
                                                  Vec3d(point.x, point.y, 0.0));
}

template <class Fn>
bool EditInstances(AttachFixture& fixture, ObjectHandle component, Fn&& edit) noexcept {
    return fixture.world
        ->With<InstancedStaticMeshComponent>(
            component, [&](InstancedStaticMeshComponent& value) noexcept { edit(value); })
        .IsOk();
}

} // namespace rocks::test::nav_instanced_mesh
