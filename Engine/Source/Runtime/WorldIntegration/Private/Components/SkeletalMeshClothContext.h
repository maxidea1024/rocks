#pragma once

#include <Cloth/ClothSolverFrame.h>
#include <Cloth/ClothTeleportMode.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 천 시뮬레이션 문맥이다(Docs/Design/ClothSimulation 13.3.6절 — UE
// FClothingSimulationContextCommon). 컴포넌트가 게임 스레드에서 채우고 인스턴스의 진행·되돌림이
// 읽는다. 인스턴스가 하나 가진다(UE도 문맥 하나).
namespace rocks {

// 문맥 LOD 없음이다(UE CurrentOwnerLODIndex INDEX_NONE — 만든 직후, 13.3.5절 8).
inline constexpr int32 ClothContextNoLod = -1;

struct SkeletalMeshClothContext {
    explicit SkeletalMeshClothContext(Allocator& allocator) noexcept
        : boneTransforms(allocator), boneMatrices(allocator) {
    }

    // 메시 본마다 컴포넌트 공간 transform이다(UE BoneTransforms). 비면 진행하지 않는다.
    Array<Transform3f> boneTransforms;
    // 메시 본마다 기준 pose → 컴포넌트 행렬이다(UE RefToLocals — CXD32).
    Array<Mat4> boneMatrices;
    // 컴포넌트 → 월드다(UE ComponentToWorld).
    Transform componentToWorld;
    // World 중력이다(cm/s² — UE WorldGravity).
    Vec3 gravity{0.0f, 0.0f, ClothDefaultGravityZ};
    // 최대 물리 delta로 자른 진행 시간(초)이다.
    float deltaTime = 0.0f;
    ClothTeleportMode teleportMode = ClothTeleportMode::None;
    // 관성 비율이다(UE VelocityScale — 4.3절 식).
    float velocityScale = 0.0f;
    // 컴포넌트 clothMaxDistanceScale·clothGeometryScale이다.
    float maxDistanceScale = 1.0f;
    float geometryScale = 1.0f;
    // 예측 LOD다(UE CurrentOwnerLODIndex).
    int32 lod = ClothContextNoLod;
};

} // namespace rocks
