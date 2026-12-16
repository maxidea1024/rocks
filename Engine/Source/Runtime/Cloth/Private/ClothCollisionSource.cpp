#include <Cloth/ClothCollisionSource.h>

#include <Core/Assert.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/SimpleCollision.h>

#include "ClothCollisionAxis.h"
#include "ClothExternalSpace.h"

// 충돌 원천 캐시·덧붙이기다(Docs/Design/ClothSimulation 11.7.6절 — UE FClothCollisionSource::
// ExtractCollisions, SkeletalMeshComponentPhysics.cpp:173–292).
namespace rocks {

namespace {

int32 ClothSourceBoneIndex(Span<const Name> boneNames, Name bone) noexcept {
    for (usize index = 0; index < boneNames.Size(); ++index) {
        if (boneNames[index] == bone) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<void> ClothSourceSphere(ClothCollisionSourceShapes& out, int32 bone, const Vec3d& position,
                               float radius) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = bone;
    sphere.radius = radius;
    sphere.localPosition = position;
    return out.spheres.TryPushBack(sphere);
}

// 구 둘과 연결 하나다(UE 연결 번호 = 넣은 뒤 구 수 − 2, − 1).
Result<void> ClothSourceConnection(ClothCollisionSourceShapes& out, int32 bone,
                                   const Vec3d& position0, float radius0, const Vec3d& position1,
                                   float radius1) noexcept {
    if (auto pushed = ClothSourceSphere(out, bone, position0, radius0); !pushed) {
        return pushed;
    }

    if (auto pushed = ClothSourceSphere(out, bone, position1, radius1); !pushed) {
        return pushed;
    }

    ClothCollisionConnection connection;
    connection.sphere0 = static_cast<int32>(out.spheres.Size()) - 2;
    connection.sphere1 = static_cast<int32>(out.spheres.Size()) - 1;
    return out.connections.TryPushBack(connection);
}

// 11.7.6절 캐시 1–3: body 하나의 구 → 캡슐 → 테이퍼드 캡슐이다.
Result<void> ClothSourceBody(const SimpleCollision& geometry, int32 bone,
                             ClothCollisionSourceShapes& out) noexcept {
    for (const CollisionSphere& sphere : geometry.spheres) {
        if (auto pushed = ClothSourceSphere(out, bone, sphere.center, sphere.radius); !pushed) {
            return pushed;
        }
    }

    for (const CollisionCapsule& capsule : geometry.capsules) {
        const Vec3d halfDim = cloth_solver::ClothCollisionUpAxis(capsule.rotation) *
                              static_cast<double>(capsule.length / 2.0f);
        if (auto pushed = ClothSourceConnection(out, bone, capsule.center - halfDim, capsule.radius,
                                                capsule.center + halfDim, capsule.radius);
            !pushed) {
            return pushed;
        }
    }

    // 테이퍼드 캡슐은 구0이 + 쪽이다(캡슐과 부호가 반대 — UE 그대로).
    for (const CollisionTaperedCapsule& tapered : geometry.taperedCapsules) {
        const Vec3d halfDim = cloth_solver::ClothCollisionUpAxis(tapered.rotation) *
                              static_cast<double>(tapered.length / 2.0f);
        if (auto pushed =
                ClothSourceConnection(out, bone, tapered.center + halfDim, tapered.radius0,
                                      tapered.center - halfDim, tapered.radius1);
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// float 원천 뼈를 넓히고 회전을 double로 정규화한다(UE 컴포넌트 공간 transform은 double pose —
// 천 기준 본과 같은 처리, 9.8.3절). IsValid 검사를 지난 값만 받는다.
Transform3d ClothSourceWidenBone(const Transform3f& bone) noexcept {
    Transform3d wide = bone.ToTransform3d();
    const Result<Quatd> unit = wide.rotation.TryNormalize();
    ROCKS_ASSERT(unit);
    wide.rotation = unit.Value();
    return wide;
}

bool ClothSourceValidConnection(const ClothCollisionSourceShapes& source,
                                const ClothCollisionConnection& connection) noexcept {
    const usize count = source.spheres.Size();
    return connection.sphere0 >= 0 && connection.sphere1 >= 0 &&
           static_cast<usize>(connection.sphere0) < count &&
           static_cast<usize>(connection.sphere1) < count &&
           connection.sphere0 != connection.sphere1;
}

} // namespace

Result<void> ExtractClothCollisionSourceBodies(const PhysicsAsset& asset,
                                               ClothCollisionSourceBodies& out) noexcept {
    out.boneNames.Clear();
    out.shapes.spheres.Clear();
    out.shapes.connections.Clear();
    if (auto reserved = out.boneNames.TryReserve(asset.bodies.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < asset.bodies.Size(); ++index) {
        const PhysicsAssetBody& body = asset.bodies[index];
        (void)out.boneNames.TryPushBack(body.boneName);
        if (auto extracted = ClothSourceBody(body.geometry, static_cast<int32>(index), out.shapes);
            !extracted) {
            return extracted;
        }
    }

    return Result<void>::Success();
}

Result<void> BindClothCollisionSource(const ClothCollisionSourceBodies& bodies,
                                      Span<const Name> sourceMeshBoneNames,
                                      ClothCollisionSourceShapes& out) noexcept {
    out.spheres.Clear();
    out.connections.Clear();
    const Span<const ClothCollisionSphere> spheres = bodies.shapes.spheres.View();
    const Span<const ClothCollisionConnection> connections = bodies.shapes.connections.View();
    // 구는 body 차례로 이어져 있다. body마다 [first, end) 구간을 묶고, 그 구간을 가리키는 연결을
    // 같은 차례로 옮긴다(한 번에 꺼내기와 같은 차례).
    usize sphere = 0;
    usize connection = 0;
    for (usize body = 0; body < bodies.boneNames.Size(); ++body) {
        const usize first = sphere;
        while (sphere < spheres.Size() && spheres[sphere].bone == static_cast<int32>(body)) {
            ++sphere;
        }

        const usize connectionFirst = connection;
        while (connection < connections.Size() &&
               static_cast<usize>(connections[connection].sphere0) < sphere) {
            ROCKS_ASSERT(static_cast<usize>(connections[connection].sphere0) >= first &&
                         static_cast<usize>(connections[connection].sphere1) >= first &&
                         static_cast<usize>(connections[connection].sphere1) < sphere);
            ++connection;
        }

        // UE FindBoneIndex가 INDEX_NONE이면 그 body를 뺀다.
        const int32 bone = ClothSourceBoneIndex(sourceMeshBoneNames, bodies.boneNames[body]);
        if (bone < 0) {
            continue;
        }

        const int32 base = static_cast<int32>(out.spheres.Size()) - static_cast<int32>(first);
        for (usize index = first; index < sphere; ++index) {
            ClothCollisionSphere bound = spheres[index];
            bound.bone = bone;
            if (auto pushed = out.spheres.TryPushBack(bound); !pushed) {
                return pushed;
            }
        }

        for (usize index = connectionFirst; index < connection; ++index) {
            ClothCollisionConnection bound = connections[index];
            bound.sphere0 += base;
            bound.sphere1 += base;
            if (auto pushed = out.connections.TryPushBack(bound); !pushed) {
                return pushed;
            }
        }
    }

    // 모든 구·연결이 어느 body에 들었다(계약 — 구 bone이 body 차례로 늘어남).
    ROCKS_ASSERT(sphere == spheres.Size() && connection == connections.Size());
    return Result<void>::Success();
}

Transform ClothCollisionSourceToCloth(const Transform& sourceComponentToWorld,
                                      const Transform& clothComponentToWorld) noexcept {
    ROCKS_ASSERT(sourceComponentToWorld.IsValid());
    const Transform3d inverse = cloth_solver::ClothExternalSpaceInverse(clothComponentToWorld);
    const Transform3d composed =
        Transform3d::MultiplyDiscardShear(sourceComponentToWorld.ToTransform3d(), inverse);
    return Transform(composed.rotation, composed.translation, composed.scale);
}

Result<void> AppendClothCollisionSource(const ClothCollisionSourceShapes& source,
                                        Span<const Transform3f> sourceBoneTransforms,
                                        const Transform& sourceToCloth,
                                        ClothCollisionData& out) noexcept {
    // 검사를 먼저 마쳐 실패해도 out이 그대로다.
    if (!sourceToCloth.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ClothCollisionSphere& sphere : source.spheres) {
        if (sphere.bone >= 0 && static_cast<usize>(sphere.bone) < sourceBoneTransforms.Size() &&
            !sourceBoneTransforms[static_cast<usize>(sphere.bone)].IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const ClothCollisionConnection& connection : source.connections) {
        if (!ClothSourceValidConnection(source, connection)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize sphereBase = out.spheres.Size();
    if (auto reserved = out.spheres.TryReserve(sphereBase + source.spheres.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved =
            out.connections.TryReserve(out.connections.Size() + source.connections.Size());
        !reserved) {
        return reserved;
    }

    const Transform3d toCloth = sourceToCloth.ToTransform3d();
    for (const ClothCollisionSphere& cached : source.spheres) {
        // UE GetBoneTransform(번호, 항등) × K다. 범위 밖 번호는 항등 뼈다.
        const bool inRange =
            cached.bone >= 0 && static_cast<usize>(cached.bone) < sourceBoneTransforms.Size();
        const Transform3d bone =
            inRange ? ClothSourceWidenBone(sourceBoneTransforms[static_cast<usize>(cached.bone)])
                    : Transform3d::Identity();
        const Transform3d placed = Transform3d::MultiplyDiscardShear(bone, toCloth);
        ClothCollisionSphere sphere;
        // UE TransformPosition: R(S × p) + T(회전을 다시 정규화하지 않는다).
        sphere.localPosition =
            placed.rotation.RotateVector(cached.localPosition * placed.scale) + placed.translation;
        // UE float Radius *= double scale X다.
        sphere.radius = static_cast<float>(static_cast<double>(cached.radius) * placed.scale.x);
        sphere.bone = -1;
        (void)out.spheres.TryPushBack(sphere);
    }

    // 연결 번호에는 붙이기 전 구 수를 더한다(UE SMCP:285는 연결 수를 더한다 — 고친다).
    const auto offset = static_cast<int32>(sphereBase);
    for (const ClothCollisionConnection& cached : source.connections) {
        ClothCollisionConnection connection;
        connection.sphere0 = cached.sphere0 + offset;
        connection.sphere1 = cached.sphere1 + offset;
        (void)out.connections.TryPushBack(connection);
    }

    return Result<void>::Success();
}

} // namespace rocks
