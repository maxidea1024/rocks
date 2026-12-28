#include "StaticMeshPortTransforms.h"

#include "StaticMeshPortInstanceData.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// StaticMesh 포트의
// 변환이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 "변환" — UE
// UpdateTransforms 761–818).
namespace rocks {

namespace {

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// ISM이면 인스턴스마다 World 변환을 담는다(아니면 빔). 할당 실패면 빈 목록이다(인스턴스 번호가
// 범위 밖과 같은 길 — 컴포넌트 변환).
void ReadInstances(StaticMeshPortInstanceData& state, World& world) noexcept {
    state.ismTransforms.Clear();
    (void)world.With<InstancedStaticMeshComponent>(
        state.sourceComponent, [&](InstancedStaticMeshComponent& instances) noexcept {
            const int32 count = instances.GetInstanceCount();
            if (count <= 0 || !state.ismTransforms.TryReserve(static_cast<usize>(count))) {
                return;
            }

            for (int32 index = 0; index < count; ++index) {
                auto transform = instances.GetInstanceTransform(index, true);
                // 용량을 잡았으므로 실패하지 않는다. 읽지 못한 인스턴스는 컴포넌트 변환이다.
                (void)state.ismTransforms.TryPushBack(transform ? transform.Value()
                                                                : state.componentWorldTransform);
            }
        });
}

} // namespace

Mat4d StaticMeshPortInverseTransposed(const Transform& transform) noexcept {
    const Vec3d reciprocal = detail::SafeScaleReciprocal(transform.scale);
    const Mat4d inverseTranslation = Mat4d::Translation(-transform.translation);
    const Mat4d inverseRotation =
        Transform(transform.rotation.Conjugate(), Vec3d::Zero(), Vec3d::One()).ToMatrix();
    const Mat4d inverse = inverseTranslation * inverseRotation * Mat4d::Scale(reciprocal);
    return inverse.Transposed();
}

void StaticMeshPortReadTransforms(StaticMeshPortInstanceData& state, World* world) noexcept {
    state.systemWorldTransform = state.instance->GetTransform();
    state.tileOffset = -(Vec3d(state.instance->LwcTile()) * static_cast<double>(PlumeLwcTileSize));
    state.componentWorldTransform = state.systemWorldTransform;
    state.ismTransforms.Clear();
    if (world == nullptr || state.sourceComponent.IsNull()) {
        return;
    }

    auto component = world->With<StaticMeshComponent>(
        state.sourceComponent,
        [](StaticMeshComponent& mesh) noexcept { return mesh.WorldTransformOrComponents(); });
    if (!component) {
        return;
    }

    state.componentWorldTransform = component.Value();
    ReadInstances(state, *world);
}

void StaticMeshPortReadPhysicsVelocity(StaticMeshPortInstanceData& state, World* world) noexcept {
    state.physicsVelocity = Vec3::Zero();
    if (world == nullptr || state.sourceComponent.IsNull()) {
        return;
    }

    auto velocity = world->With<PrimitiveComponent>(state.sourceComponent,
                                                    [](PrimitiveComponent& primitive) noexcept {
                                                        return primitive.GetPhysicsLinearVelocity();
                                                    });
    if (velocity) {
        state.physicsVelocity = ToFloat(velocity.Value());
    }
}

void StaticMeshPortApplyTransforms(StaticMeshPortInstanceData& state) noexcept {
    const bool instanced = state.instanceIndex >= 0 &&
                           static_cast<usize>(state.instanceIndex) < state.ismTransforms.Size();
    Transform mesh = instanced ? state.ismTransforms[static_cast<usize>(state.instanceIndex)]
                               : state.componentWorldTransform;
    state.ownerToMeshVector = ToFloat(mesh.translation - state.systemWorldTransform.translation);
    mesh.translation = mesh.translation + state.tileOffset;
    state.transform = Mat4(mesh.ToMatrix());
    state.transformInverseTransposed = Mat4(StaticMeshPortInverseTransposed(mesh));
    state.rotation = Quat(mesh.rotation);
    state.scale = ToFloat(mesh.scale);
}

void StaticMeshPortKeepPrevious(StaticMeshPortInstanceData& state) noexcept {
    state.prevTransform = state.transform;
    state.prevTransformInverseTransposed = state.transformInverseTransposed;
    state.prevRotation = state.rotation;
    state.prevScale = state.scale;
}

} // namespace rocks
