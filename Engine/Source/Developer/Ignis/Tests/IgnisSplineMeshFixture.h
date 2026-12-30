#pragma once

#include "IgnisExtractFixture.h"

#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 스플라인으로 휘는 메시의 굽기 시험 지원이다(Docs/Design/Ignis 14.8.8절).
namespace rocks::ignis_extract_test {

// 휘는 메시 Actor의 Entity Guid 위 64 bit다(아래는 시험이 주는 번호 — 굽기 키가 정해진다).
inline constexpr uint64 SplineEntityHigh = 0x49474e53504c0000ull;
// Cornell box에서 떨어진 자리(cm)다.
inline constexpr Vec3d SplineLocation(3000.0, 0.0, 0.0);

// 길이 1000 cm를 오르며 조금 도는 구간이다. 시험 메시는 한 변 1 cm 육면체라 단면을 배율로 키운다.
inline SplineMeshParams RampSpline() noexcept {
    SplineMeshParams params;
    params.startTangent = Vec3d(1000.0, 0.0, 0.0);
    params.endPos = Vec3d(1000.0, 200.0, 300.0);
    params.endTangent = Vec3d(1000.0, 400.0, 600.0);
    params.startScale = Vec2d(200.0, 20.0);
    params.endScale = Vec2d(200.0, 20.0);
    params.endRoll = 0.3;
    return params;
}

// scene에 Actor 하나와 휘는 메시 하나를 둔다. id가 같으면 World가 달라도 굽기 키가 같다. mesh가
// 비면 fixture의 육면체다. 실패하면 null이다.
inline ObjectHandle SpawnSplineMesh(Fixture& fixture, TestWorld& scene,
                                    const SplineMeshParams& params, uint64 id,
                                    AssetId mesh = {}) noexcept {
    World& world = *scene.world;
    SpawnParams spawn;
    spawn.level = scene.level;
    spawn.entityGuid = Guid{SplineEntityHigh, id};
    auto actor = world.SpawnActor<Actor>(spawn);
    if (!actor) {
        return {};
    }

    auto component = world.AddComponent<SplineMeshComponent>(actor.Value());
    if (!component) {
        return {};
    }

    SoftObjectRef<StaticMesh> reference(fixture.env.allocator);
    if (!reference.TryAssign(mesh.IsNull() ? fixture.mesh : mesh, "")) {
        return {};
    }

    auto edited = world.With<SplineMeshComponent>(
        component.Value(), [&](SplineMeshComponent& value) noexcept -> Result<void> {
            if (auto placed = value.SetRelativeTransform(
                    Transform(Quatd::Identity(), SplineLocation, Vec3d::One()));
                !placed) {
                return placed;
            }

            if (auto set = value.SetStaticMesh(reference); !set) {
                return set;
            }

            return value.SetSpline(params);
        });
    return edited ? component.Value() : ObjectHandle{};
}

} // namespace rocks::ignis_extract_test
