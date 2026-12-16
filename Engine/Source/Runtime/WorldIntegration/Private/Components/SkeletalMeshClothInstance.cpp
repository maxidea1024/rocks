#include "SkeletalMeshClothInstance.h"

#include <Core/Assert.h>
#include <Cloth/ClothResultInput.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

#include "SkeletalMeshClothSettings.h"

// 천 시뮬레이션 인스턴스다(Docs/Design/ClothSimulation 13.3.5–13.3.8절 — CX7b1b2a).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClothInstance{"WorldIntegration.SkeletalMeshCloth"};
// solver 배율 하한이다(UE UE_SMALL_NUMBER — float 1e-8f, 9.8.1절).
constexpr float ClothInstanceSmallScale = 1.0e-8f;

} // namespace

SkeletalMeshClothInstance::SkeletalMeshClothInstance(Allocator& allocator,
                                                     SharedPtr<const SkinnedMeshShared> mesh,
                                                     float maxPhysicsDelta) noexcept
    : allocator_(&allocator), mesh_(Move(mesh)), dataIndices_(allocator), lodHasCloth_(allocator),
      context_(allocator), maxPhysicsDelta_(maxPhysicsDelta) {
    ROCKS_ASSERT(mesh_);
}

bool SkeletalMeshClothInstance::UsesCloth(const SkinnedMeshShared& mesh) noexcept {
    for (const SkinnedMeshLodInfo& lod : mesh.lods) {
        if (!lod.clothDataIndices.IsEmpty()) {
            return true;
        }
    }

    return false;
}

Result<void> SkeletalMeshClothInstance::Create() noexcept {
    const SkinnedMeshShared& mesh = *mesh_;
    // 쓰이는 천 표다(UE GetClothingAssetsInUse — 천 데이터 번호 순으로 더한다).
    Array<bool> used(*allocator_);
    if (!used.TryResize(mesh.cloth.Size()) || !lodHasCloth_.TryResize(mesh.lods.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize lod = 0; lod < mesh.lods.Size(); ++lod) {
        const Array<uint32>& indices = mesh.lods[lod].clothDataIndices;
        // 더하는 천은 쓰이는 천 전부라 섹션이 있는 LOD는 늘 매핑이 있다(UE EndCreateActor).
        lodHasCloth_[lod] = !indices.IsEmpty();
        for (const uint32 index : indices) {
            ROCKS_ASSERT(index < used.Size());
            used[index] = true;
        }
    }

    auto solver = UniquePtr<ClothSolver>::TryMake(*allocator_, *allocator_);
    if (!solver) {
        return Result<void>::Failure(solver.Error());
    }

    solver_ = Move(solver.Value());
    dataIndices_.Clear();
    solverLocation_ = context_.componentToWorld.translation;
    solverRotation_ = context_.componentToWorld.rotation;
    solverScale_ =
        1.0 / static_cast<double>(math::Max(context_.geometryScale, ClothInstanceSmallScale));
    const ClothSolverFrame frame = MakeFrame();
    for (usize index = 0; index < used.Size(); ++index) {
        if (!used[index]) {
            continue;
        }

        const SkinnedMeshCloth& cloth = mesh.cloth[index];
        ROCKS_ASSERT(cloth.data);
        auto added =
            solver_->AddCloth(*cloth.data, frame, cloth.hasCollision ? &cloth.collision : nullptr);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (!dataIndices_.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

int32 SkeletalMeshClothInstance::ClothLodFor(uint32 cloth, int32 lod) const noexcept {
    const ClothingData& data = *mesh_->cloth[dataIndices_[cloth]].data;
    if (lod < 0 || static_cast<usize>(lod) >= data.lodMap.Size()) {
        return ClothNoLod;
    }

    const int32 clothLod = data.lodMap[static_cast<usize>(lod)];
    return clothLod >= 0 && static_cast<usize>(clothLod) < data.lods.Size() ? clothLod : ClothNoLod;
}

bool SkeletalMeshClothInstance::ShouldSimulateLod(int32 lod) const noexcept {
    if (lod < 0 || static_cast<usize>(lod) >= lodHasCloth_.Size() ||
        !lodHasCloth_[static_cast<usize>(lod)]) {
        return false;
    }

    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const int32 clothLod = ClothLodFor(cloth, lod);
        if (clothLod != ClothNoLod && !mesh_->cloth[dataIndices_[cloth]]
                                           .data->lods[static_cast<usize>(clothLod)]
                                           .simMesh.positions.IsEmpty()) {
            return true;
        }
    }

    return false;
}

ClothSolverFrame SkeletalMeshClothInstance::MakeFrame() const noexcept {
    namespace settings = skeletal_mesh_cloth_settings;
    ClothSolverFrame frame;
    frame.deltaTime = context_.deltaTime;
    frame.teleportMode = context_.teleportMode;
    frame.velocityScale = context_.velocityScale;
    frame.timeStepSmoothing = settings::TimeStepSmoothingVar.Get();
    frame.maxRelativeVelocity = settings::MaxVelocityVar.Get();
    frame.globalMaxLinearVelocity = settings::GlobalMaxLinearVelocityVar.Get();
    frame.globalMaxLinearAcceleration = settings::GlobalMaxLinearAccelerationVar.Get();
    frame.globalMaxAngularVelocity = settings::GlobalMaxAngularVelocityVar.Get();
    frame.globalMaxAngularAcceleration = settings::GlobalMaxAngularAccelerationVar.Get();
    frame.boneMatrices = context_.boneMatrices.View();
    frame.boneTransforms = context_.boneTransforms.View();
    frame.componentToWorld = context_.componentToWorld;
    frame.solverOrigin = context_.componentToWorld.translation;
    frame.solverScale = solverScale_;
    frame.gravity = context_.gravity;
    frame.gravityMultiplier = settings::GravityMultiplierVar.Get();
    frame.timeDependentIterations = !settings::DisableTimeDependentIterationsVar.Get();
    // UE MeshScale = (float)world scale GetMax() × (1 / LocalSpaceScale)(9.6.2절 반올림 순서).
    const Vec3d& scale = context_.componentToWorld.scale;
    const float maxScale = static_cast<float>(math::Max(math::Max(scale.x, scale.y), scale.z));
    frame.meshScale = static_cast<float>(static_cast<double>(maxScale) * (1.0 / solverScale_));
    frame.maxDistanceScale = context_.maxDistanceScale;
    frame.pointBasedWindDisablesAerodynamics = settings::LegacyDisablesAccurateWindVar.Get();
    frame.triangleIntersectionMaxDelta = settings::TriangleIntersectionMaxDeltaVar.Get();
    return frame;
}

bool SkeletalMeshClothInstance::Simulate() noexcept {
    if (!ShouldSimulateLod(context_.lod)) {
        // UE ForceClothNextUpdateTeleportAndReset_AnyThread → Cloth->Reset()(CXD33).
        resetPending_ = true;
        return true;
    }

    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        // 범위 밖 LOD는 ClothLodFor가 ClothNoLod로 바꿔 실패하지 않는다.
        (void)solver_->SetActiveLod(cloth, ClothLodFor(cloth, context_.lod));
    }

    // 본이 없는 문맥은 진행하지 않는다(UE zero bones — 13.3.6절 5). delta 0은 UE도 돌아간다.
    if (context_.boneTransforms.IsEmpty() || context_.deltaTime == 0.0f) {
        return true;
    }

    ClothSolverFrame frame = MakeFrame();
    if (resetPending_ && frame.teleportMode < ClothTeleportMode::TeleportAndReset) {
        frame.teleportMode = ClothTeleportMode::TeleportAndReset;
    }

    resetPending_ = false;
    auto stepped = solver_->Step(frame);
    if (stepped || stepped.Error() == ErrorCode::OutOfMemory) {
        // 진행한 frame의 L·회전이 solver 공간이 된다(UE SetLocalSpaceLocation·Rotation).
        solverLocation_ = frame.solverOrigin;
        solverRotation_ = context_.componentToWorld.rotation;
    }

    if (stepped) {
        return true;
    }

    if (stepped.Error() == ErrorCode::OutOfMemory) {
        // 자기 충돌 구 늘리기 실패도 진행한 결과다(12.3.6절 — CXD34).
        Log::Warning(LogSkeletalMeshClothInstance,
                     "Cloth simulation step ran out of memory: {Error}",
                     ErrorCodeName(stepped.Error()));
        return true;
    }

    Log::Error(LogSkeletalMeshClothInstance, "Cloth simulation step failed: {Error}",
               ErrorCodeName(stepped.Error()));
    return false;
}

void SkeletalMeshClothInstance::Writeback(Span<const Transform3f> componentSpace,
                                          Span<ClothSimResult> results) const noexcept {
    for (ClothSimResult& result : results) {
        result.positions.Clear();
        result.normals.Clear();
    }

    if (!ShouldSimulateLod(context_.lod)) {
        return;
    }

    ClothResultInput input;
    input.componentToWorld = context_.componentToWorld;
    input.componentSpaceTransforms = componentSpace;
    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const uint32 index = dataIndices_[cloth];
        ROCKS_ASSERT(index < results.Size());
        if (auto written = solver_->GetResult(cloth, input, results[index]); !written) {
            Log::Error(LogSkeletalMeshClothInstance,
                       "Cloth {Cloth} simulation result could not be read: {Error}", index,
                       ErrorCodeName(written.Error()));
        }
    }
}

Result<void> SkeletalMeshClothInstance::HardReset() noexcept {
    // 천을 모두 지우고 같은 쓰이는 천을 다시 더한다(UE RefreshClothConfig). 다음 진행은 새 천이라
    // 활성 LOD가 바뀌어 reset한다.
    solver_.Reset();
    resetPending_ = false;
    return Create();
}

BoxSphereBounds<double> SkeletalMeshClothInstance::Bounds() const noexcept {
    if (!ShouldSimulateLod(context_.lod)) {
        return {};
    }

    // UE Bounds.TransformBy(FTransform(R, L).Inverse()) — 역은 회전 R⁻¹, 이동 R⁻¹(−L), scale 1이다.
    const Quatd inverseRotation = solverRotation_.Conjugate();
    const Transform inverse(inverseRotation, inverseRotation.RotateVector(-solverLocation_),
                            Vec3d::One());
    return TransformBoxSphereBounds(solver_->CalculateBounds(), inverse.ToMatrix());
}

} // namespace rocks
