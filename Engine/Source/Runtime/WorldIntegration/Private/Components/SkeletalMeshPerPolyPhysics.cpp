#include <Collision/BodyMaterial.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Mesh/SkeletalMesh/SkeletalMeshPerPolySource.h>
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

} // namespace

void SkeletalMeshComponent::SetEnablePerPolyCollision(bool value) noexcept {
    if (enablePerPolyCollision_ == value) {
        return;
    }

    Change(enablePerPolyCollision_, value);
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
    // 없는 body를 만든다, 9.8절 차이).
    if (!mesh->perPolyCollision) {
        if (!perPolyUnavailableReported_) {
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

    // 자동 weld는 AllowsWeldToParent가 거부한다(자기 body로 남는다).
    return SkinnedMeshComponent::CreateSystemState(SystemStateKind::Physics);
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
                                   : slot < mesh->perPolySlotMaterials.Size()
                                       ? mesh->perPolySlotMaterials[slot]
                                       : BodyMaterial{};
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(value);
    }

    return Result<void>::Success();
}

BodyMaterial SkeletalMeshComponent::FallbackBodyMaterial() const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (!EnablesPerPolyCollision() || mesh == nullptr || !mesh->perPolyCollision) {
        return SkinnedMeshComponent::FallbackBodyMaterial();
    }

    // 슬롯 0이다(UE GetSimplePhysicalMaterial — 메시 BodySetup 재질이 없어 GetMaterial(0), override
    // 머티리얼이 먼저).
    if (const BodyMaterial* overridden = OverrideSlotBodyMaterial(0)) {
        return *overridden;
    }

    return mesh->perPolySlotMaterials.IsEmpty() ? BodyMaterial{} : mesh->perPolySlotMaterials[0];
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
