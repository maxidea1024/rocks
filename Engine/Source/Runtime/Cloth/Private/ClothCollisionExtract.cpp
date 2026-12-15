#include <Cloth/ClothCollisionExtract.h>

#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>

#include "ClothCollisionAxis.h"

// physics asset → 천 충돌 원천이다(Docs/Design/ClothSimulation 11.2.2절 — UE
// FClothingSimulationCollider::ExtractPhysicsAssetCollision,
// ChaosClothingSimulationCollider.cpp:539–792).
namespace rocks {

namespace {

template <typename T>
Result<void> ClothExtractPush(Array<T>& array, const T& value) noexcept {
    return array.TryPushBack(value);
}

int32 ClothExtractBoneIndex(Span<const Name> meshBoneNames, Name bone) noexcept {
    for (usize index = 0; index < meshBoneNames.Size(); ++index) {
        if (meshBoneNames[index] == bone) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<void> ClothExtractSphere(ClothCollisionData& out, int32 bone, const Vec3d& position,
                                float radius) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = bone;
    sphere.radius = radius;
    sphere.localPosition = position;
    return ClothExtractPush(out.spheres, sphere);
}

// 구 둘과 연결 하나다(UE SphereConnection — 구0을 먼저 넣는다).
Result<void> ClothExtractConnection(ClothCollisionData& out, int32 bone, const Vec3d& position0,
                                    float radius0, const Vec3d& position1, float radius1) noexcept {
    ClothCollisionConnection connection;
    connection.sphere0 = static_cast<int32>(out.spheres.Size());
    if (auto pushed = ClothExtractSphere(out, bone, position0, radius0); !pushed) {
        return pushed;
    }

    connection.sphere1 = static_cast<int32>(out.spheres.Size());
    if (auto pushed = ClothExtractSphere(out, bone, position1, radius1); !pushed) {
        return pushed;
    }

    return ClothExtractPush(out.connections, connection);
}

// 11.2.2절 3–6: body 하나의 캡슐 → 구 → 테이퍼드 캡슐 → 상자다.
Result<void> ClothExtractBody(const SimpleCollision& geometry, int32 bone,
                              ClothCollisionData& out) noexcept {
    for (const CollisionCapsule& capsule : geometry.capsules) {
        if (capsule.length == 0.0f) {
            if (auto pushed = ClothExtractSphere(out, bone, capsule.center, capsule.radius);
                !pushed) {
                return pushed;
            }

            continue;
        }

        const Vec3d halfDim = cloth_solver::ClothCollisionUpAxis(capsule.rotation) *
                              static_cast<double>(capsule.length / 2.0f);
        if (auto pushed =
                ClothExtractConnection(out, bone, capsule.center - halfDim, capsule.radius,
                                       capsule.center + halfDim, capsule.radius);
            !pushed) {
            return pushed;
        }
    }

    for (const CollisionSphere& sphere : geometry.spheres) {
        if (auto pushed = ClothExtractSphere(out, bone, sphere.center, sphere.radius); !pushed) {
            return pushed;
        }
    }

    // 테이퍼드 캡슐은 구0이 + 쪽이다(캡슐과 부호가 반대 — UE :631–634 그대로).
    for (const CollisionTaperedCapsule& tapered : geometry.taperedCapsules) {
        if (tapered.length == 0.0f) {
            const float radius =
                tapered.radius0 < tapered.radius1 ? tapered.radius1 : tapered.radius0;
            if (auto pushed = ClothExtractSphere(out, bone, tapered.center, radius); !pushed) {
                return pushed;
            }

            continue;
        }

        const Vec3d halfDim = cloth_solver::ClothCollisionUpAxis(tapered.rotation) *
                              static_cast<double>(tapered.length / 2.0f);
        if (auto pushed =
                ClothExtractConnection(out, bone, tapered.center + halfDim, tapered.radius0,
                                       tapered.center - halfDim, tapered.radius1);
            !pushed) {
            return pushed;
        }
    }

    for (const CollisionBox& source : geometry.boxes) {
        ClothCollisionBox box;
        box.bone = bone;
        box.localPosition = source.center;
        box.localRotation = source.rotation.ToQuaternion();
        // UE FKBoxElem X·Y·Z는 float다(FVector(X, Y, Z) * 0.5f — 11.2.2절).
        box.halfExtents = Vec3d(static_cast<double>(static_cast<float>(source.size.x)),
                                static_cast<double>(static_cast<float>(source.size.y)),
                                static_cast<double>(static_cast<float>(source.size.z))) *
                          0.5;
        if (auto pushed = ClothExtractPush(out.boxes, box); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ExtractClothCollision(const PhysicsAsset& asset, Span<const Name> meshBoneNames,
                                   double rootBoneScale, ClothCollisionData& out) noexcept {
    out.spheres.Clear();
    out.connections.Clear();
    out.boxes.Clear();
    out.usedBones.Clear();
    out.rootBoneScale = rootBoneScale;
    for (usize index = 0; index < asset.bodies.Size(); ++index) {
        const PhysicsAssetBody& body = asset.bodies[index];
        const int32 mapped = static_cast<int32>(out.usedBones.Size());
        if (auto pushed = ClothExtractPush(out.usedBones,
                                           ClothExtractBoneIndex(meshBoneNames, body.boneName));
            !pushed) {
            return pushed;
        }

        if (auto extracted = ClothExtractBody(body.geometry, mapped, out); !extracted) {
            return extracted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
