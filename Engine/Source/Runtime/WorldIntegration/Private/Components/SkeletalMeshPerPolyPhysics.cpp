#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkinningMatrices.h>
#include <Collision/BodyMaterial.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Mesh/SkeletalMesh/SkeletalMeshPerPolySource.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/TriangleMeshDeferral.h>

// SkeletalMeshComponent per-poly 충돌의 물리 상태다(Docs/Design/PhysicsModule 9.9.1절 PH9e2b2 —
// UE USkeletalMeshComponent bEnablePerPolyCollision: CreatePhysicsState·GetBodySetup의 per-poly
// 갈래). physics asset body 대신 PrimitiveComponent 경로로 메시 LOD 0 삼각형 body 하나를 만든다.
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalPerPolyPhysics{"WorldIntegration.SkeletalPhysics"};
// skinning 뼈 번호(uint16 — 원천 영향·boneMap 형식)로 셀 수 있는 메시 본 수다.
constexpr uint32 PerPolyMaxBones = 65536u;

} // namespace

void SkeletalMeshComponent::SetEnablePerPolyCollision(bool value) noexcept {
    if (enablePerPolyCollision_ == value) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignEnablePerPolyCollision,
                   value);
    // 대체 재질(per-poly면 슬롯 0)을 다시 정하고 새 모드로 다시 만든다(UE PostEditChangeProperty →
    // RecreatePhysicsState).
    UpdateBodyMaterialValue();
    if (!IsRegistered()) {
        return;
    }

    if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics); !recreated) {
        Log::Warning(LogSkeletalPerPolyPhysics,
                     "Skeletal mesh component #{Slot} physics state was not recreated after "
                     "changing per-poly collision: {Error}",
                     Handle().slot, ErrorCodeName(recreated.Error()));
    }
}

Result<void> SkeletalMeshComponent::CreatePerPolyState() noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 원천이 없으면 physics asset으로 바꾸지 않고 body 없이 둔다(no silent fallback — UE는 형상
    // 없는 body를 만든다, 9.8절 차이). 쿠킹한 빈 메시는 본도 이유도 없다 — 알리지 않는다.
    if (!mesh->perPolyCollision) {
        const bool empty = mesh->bones.RawBoneCount() == 0 &&
                           mesh->perPolyDeferral == TriangleMeshDeferral::None;
        if (!empty && !perPolyUnavailableReported_) {
            perPolyUnavailableReported_ = true;
            LogContextScope context("World", GetWorld().Name());
            Log::Warning(LogSkeletalPerPolyPhysics,
                         "Skeletal mesh component #{Slot} enables per-poly collision but its mesh "
                         "has no per-poly collision source ({Reason}); it has no physics body "
                         "({Code})",
                         Handle().slot, TriangleMeshDeferralName(mesh->perPolyDeferral),
                         DiagPerPolyCollisionUnavailable);
        }

        return Result<void>::Success();
    }

    // 갱신은 생성 scale을 쓴다(UE UpdateRigidBodyScaling이 per-poly에서 return — PH9e2c). per-poly
    // body는 weld하지 않으므로 이 경로만 body를 만든다. 자동 weld는 AllowsWeldToParent가 거부한다.
    // 새 body의 갱신 실패는 다시 알린다(원인이 바뀌었을 수 있다).
    perPolyScale_ = WorldScale3D();
    perPolySkinningReported_ = false;
    return SkinnedMeshComponent::CreateSystemState(SystemStateKind::Physics);
}

void SkeletalMeshComponent::UpdatePerPolyToAnim(TeleportMode teleport, bool needsSkinning,
                                                KinematicDeferral deferral) noexcept {
    // body가 없으면(원천 없음·충돌 끔) 할 일이 없다. SkipAllBones면 teleport여도 하지 않는다(UE —
    // per-poly는 Bodies가 비어 IsAnySimulatingPhysics가 거짓).
    const PhysicsBodyHandle body = BodyHandle();
    if (body.IsNull() || !HasWorld() ||
        kinematicBonesUpdateType_ == KinematicBonesUpdateToPhysics::SkipAllBones) {
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (scene == nullptr || mesh == nullptr || !mesh->perPolyCollision) {
        return;
    }

    // UE는 per-poly 갈래 앞에서 미룬다(9.9.6절 — 반영 때 이 함수를 Disallow로 다시 부른다).
    if (deferral == KinematicDeferral::Allow && DeferKinematicUpdate(teleport, needsSkinning)) {
        return;
    }

    // 렌더 상태와 상관없이 한다(UE는 MeshObject가 없으면 하지 않는다 — 9.8절 차이). 실패면 이전
    // 형상을 두고 연속 실패마다 한 번 알린다.
    if (needsSkinning) {
        Result<void> updated = SkinPerPolyVertices(*mesh);
        if (updated) {
            updated = scene->ReplaceDeformableVertices(body, perPolyVertices_.View());
        }

        if (updated) {
            perPolySkinningReported_ = false;
        } else if (!perPolySkinningReported_) {
            perPolySkinningReported_ = true;
            LogContextScope context("World", GetWorld().Name());
            Log::Warning(LogSkeletalPerPolyPhysics,
                         "Skeletal mesh component #{Slot} could not update its per-poly collision "
                         "to the current pose; it keeps the previous shape: {Error} ({Code})",
                         Handle().slot, ErrorCodeName(updated.Error()), DiagPerPolySkinningFailed);
        }
    }

    // 동적 body도 컴포넌트 자리로 놓는다(속도는 그대로 — UE SetGlobalPose). teleport 값은 그대로
    // 넘긴다(UE per-poly 갈래 — 뼈 갈래와 달리 ResetPhysics도 순간이동이다).
    scene->SetBodyTransform(body, Transform(WorldQuaternion(), WorldLocation(), perPolyScale_),
                            teleport);
}

Result<void> SkeletalMeshComponent::SkinPerPolyVertices(const SkinnedMeshShared& mesh) noexcept {
    const SkeletalMeshPerPolySource& source = *mesh.perPolyCollision;
    const PoseSkeleton& bones = mesh.bones;
    const uint32 meshBones = bones.RawBoneCount();
    // 뼈 행렬은 inverse bind × 지금 component 공간 pose다(UE CacheRefToLocalMatrices — 가시성
    // 접기 없음, 지금 LOD에 필요 없는 뼈도 마지막 값). inverse bind는 렌더 몫이다.
    const Span<const Transform3f> pose = ComponentSpaceTransforms();
    if (meshBones == 0 || meshBones > PerPolyMaxBones ||
        mesh.inverseBindMatrices.Size() !=
            static_cast<usize>(meshBones) * SkinnedInverseBindMatrixBytes ||
        pose.Size() != bones.BoneCount()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (perPolyBones_.Size() != meshBones) {
        if (auto resized = perPolyBones_.TryResize(meshBones); !resized) {
            return resized;
        }

        for (uint32 bone = 0; bone < meshBones; ++bone) {
            perPolyBones_[bone] = static_cast<uint16>(bone);
        }
    }

    if (auto resized = perPolyMatrices_.TryResize(meshBones); !resized) {
        return resized;
    }

    if (auto resized = perPolyVertices_.TryResize(source.vertices.Size()); !resized) {
        return resized;
    }

    ComputeSkinningMatrices(bones, pose, mesh.inverseBindMatrices.View(), perPolyBones_.View(), {},
                            Span<SkinningMatrix>(perPolyMatrices_.Data(), perPolyMatrices_.Size()));

    // 정점 = Σ 가중치 × (쉬는 자세 정점 · 뼈 행렬)이다(가중치 정규화·morph 없음 — UE
    // ComputeSkinnedPositions).
    const usize influences = source.influencesPerVertex;
    for (usize vertex = 0; vertex < source.vertices.Size(); ++vertex) {
        const Vec3d& rest = source.vertices[vertex];
        double skinned[SkinningMatrixColumns] = {};
        for (usize slot = 0; slot < influences; ++slot) {
            const usize at = vertex * influences + slot;
            const double weight = source.influenceWeights[at];
            if (weight == 0.0) {
                continue;
            }

            const uint16 bone = source.influenceBones[at];
            if (bone >= meshBones) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            const SkinningMatrix& matrix = perPolyMatrices_[bone];
            for (int axis = 0; axis < SkinningMatrixColumns; ++axis) {
                const float* column = matrix.columns[axis];
                skinned[axis] += weight * (column[0] * rest.x + column[1] * rest.y +
                                           column[2] * rest.z + column[3]);
            }
        }

        perPolyVertices_[vertex] = Vec3d(skinned[0], skinned[1], skinned[2]);
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (!EnablesPerPolyCollision() || mesh == nullptr || !mesh->perPolyCollision) {
        return SkinnedMeshComponent::BuildBodyGeometry(geometry);
    }

    // 쉬는 자세 정점·삼각형·슬롯의 사본이다(UE 쿠킹 trimesh — 장면이 자세마다 정점만 바꾼다).
    const SkeletalMeshPerPolySource& source = *mesh->perPolyCollision;
    Allocator& allocator = bodies_.GetAllocator();
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TriangleMeshData& data = *made.Value();
    if (!data.vertices.TryAppend(source.vertices.View()).IsOk() ||
        !data.indices.TryAppend(source.indices.View()).IsOk() ||
        !data.materialSlots.TryAppend(source.materialSlots.View()).IsOk()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // complex-as-simple(정적 메시 ComplexAsSimple과 같은 역할·운동 규칙 — 7.1.29절)이고 단면이다.
    BodyShapeElement element = BodyShapeElement::DeformableTriangleMesh(Move(made.Value()));
    element.simpleQuery = true;
    element.complexQuery = true;
    element.doubleSided = false;
    element.motionRule = BodyElementMotionRule::NoSimpleWhenDynamic;
    return geometry.Add(element);
}

Result<void>
SkeletalMeshComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (!EnablesPerPolyCollision() || mesh == nullptr || !mesh->perPolyCollision) {
        return SkinnedMeshComponent::BuildTriangleMaterials(out);
    }

    // body override 재질이 있으면 비운다(UE GetComplexPhysicalMaterials — 정적 메시와 같다).
    if (HasOverrideBodyMaterial()) {
        return Result<void>::Success();
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + mesh->materialSlotCount); !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < mesh->materialSlotCount; ++slot) {
        const BodyMaterial* overridden = OverrideSlotBodyMaterial(slot);
        const BodyMaterial value = overridden != nullptr ? *overridden
                                   : slot < mesh->slotBodyMaterials.Size()
                                       ? mesh->slotBodyMaterials[slot]
                                       : BodyMaterial{};
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(value);
    }

    return Result<void>::Success();
}

BodyMaterial SkeletalMeshComponent::FallbackBodyMaterial() const noexcept {
    // 모드와 상관없이 슬롯 0이다(UE GetSimplePhysicalMaterial의 GetPhysicsMaterialBase —
    // GetMaterial(0), override 머티리얼이 먼저 — 9.9.12절 PH9e13a). 뼈 body는 body 재질이 없을 때,
    // per-poly body는 늘 쓴다(메시 BodySetup 재질이 없다).
    if (const BodyMaterial* overridden = OverrideSlotBodyMaterial(0)) {
        return *overridden;
    }

    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    return mesh == nullptr || mesh->slotBodyMaterials.IsEmpty() ? BodyMaterial{}
                                                                : mesh->slotBodyMaterials[0];
}

bool SkeletalMeshComponent::AllowsWeldToParent() noexcept {
    if (!EnablesPerPolyCollision()) {
        return true;
    }

    // UE는 weld한다. Rocks는 deformable 형상 교체가 부분 형상이 돼야 해서 미룬다(9.8절 차이).
    // 다시 만들 때마다 weld를 시도하므로 컴포넌트마다 한 번 알린다.
    if (!perPolyWeldReported_) {
        perPolyWeldReported_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogSkeletalPerPolyPhysics,
                     "Skeletal mesh component #{Slot} uses per-poly collision and does not weld to "
                     "its parent; it keeps its own body ({Code})",
                     Handle().slot, DiagPerPolyWeldUnsupported);
    }

    return false;
}

bool SkeletalMeshComponent::CouplesTransformWithBody() const noexcept {
    // per-poly body는 애니메이션 갱신 자리만 옮기고(UE SkipPhysicsUpdate — PH9e2c), 그 결과는
    // 컴포넌트에 되돌리지 않는다(UE SyncComponentToRBPhysics — GetBodyInstance null).
    return !EnablesPerPolyCollision();
}

} // namespace rocks
