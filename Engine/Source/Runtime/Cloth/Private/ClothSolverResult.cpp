#include <Cloth/ClothSolver.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

#include "ClothSolverInternal.h"

namespace rocks {

namespace cloth_solver {

namespace {

// UE check(LocalSpaceScale > UE_SMALL_NUMBER)의 문턱이다. UE_SMALL_NUMBER는 float 1e-8f라 double로
// 넓힌 값(9.99999994e-9)과 비교한다(9.8.2절).
constexpr double ClothSolverScaleMinimum = static_cast<double>(1.0e-8f);

// float 본 transform을 넓히고 회전을 double로 정규화한다. UE BoneTransforms는 double pose라,
// 넓히기만 한 |q|² 오차 1e-7이 관성 계산에 매 Step 가짜 회전을 만든다(9.8.3절, 10.2.4절 4).
// IsValid 검사를 지난 본만 받으므로 정규화는 실패하지 않는다.
Transform3d ClothWidenBone(const Transform3f& bone) noexcept {
    Transform3d wide = bone.ToTransform3d();
    const Result<Quatd> unit = wide.rotation.TryNormalize();
    ROCKS_ASSERT(unit);
    wide.rotation = unit.Value();
    return wide;
}

} // namespace

Transform3f ComponentToSolver(const Transform& componentToWorld, const Vec3d& solverOrigin,
                              double solverScale) noexcept {
    // UE AddToTranslation(−L) → MultiplyScale3D(1/s) → ScaleTranslation(1/s) → FTransform3f다.
    const double inverseScale = 1.0 / solverScale;
    Transform3d result = componentToWorld.ToTransform3d();
    result.translation = result.translation + (-solverOrigin);
    result.scale = result.scale * Vec3d(inverseScale, inverseScale, inverseScale);
    result.translation = result.translation * inverseScale;
    return result.RoundToTransform3f();
}

bool ValidComponentToWorld(const ClothSolverFrame& frame) noexcept {
    return frame.componentToWorld.IsValid();
}

bool ValidReferenceBone(const ClothingSimulationView& data,
                        const ClothSolverFrame& frame) noexcept {
    const int32 bone = data.referenceBoneIndex;
    if (bone < 0 || static_cast<usize>(bone) >= frame.boneTransforms.Size()) {
        return true;
    }

    return frame.boneTransforms[static_cast<usize>(bone)].IsValid();
}

bool ValidSolverSpace(const ClothSolverFrame& frame) noexcept {
    return frame.solverOrigin.IsFinite() && math::IsFinite(frame.solverScale) &&
           frame.solverScale > ClothSolverScaleMinimum;
}

void CaptureReferenceSpace(ClothSolverCloth& cloth, const ClothSolverFrame& frame) noexcept {
    // UE GetReferenceBoneTransform: 본이 있으면 BoneTransforms[i] * ComponentToWorld, 없으면
    // ComponentToWorld다. 그 뒤 scale을 1로 둔다(ChaosClothingSimulationCloth.cpp:1005–1006). 본은
    // double로 정규화한다(ClothWidenBone).
    const int32 bone = cloth.data.referenceBoneIndex;
    const Transform3d componentToWorld = frame.componentToWorld.ToTransform3d();
    Transform3d reference = componentToWorld;
    if (bone >= 0 && static_cast<usize>(bone) < frame.boneTransforms.Size()) {
        // ValidReferenceBone(IsValid) 검사를 지난 본이다.
        reference = Transform3d::MultiplyDiscardShear(
            ClothWidenBone(frame.boneTransforms[static_cast<usize>(bone)]), componentToWorld);
    }

    reference.scale = Vec3d(1.0, 1.0, 1.0);
    cloth.referenceSpace = reference;
}

} // namespace cloth_solver

Result<bool> ClothSolver::GetResult(uint32 cloth, const ClothResultInput& input,
                                    ClothSimResult& out) const noexcept {
    if (!state_ || cloth >= state_->cloths.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const ClothSolverState& state = *state_;
    const ClothSolverCloth& target = state.cloths[cloth];
    out.positions.Clear();
    out.normals.Clear();
    out.transform = Transform::Identity();
    out.componentRelativeTransform = Transform::Identity();
    out.lod = 0;
    // 활성 LOD를 바꾸고 진행하지 않았으면 옛 LOD 결과를 내지 않는다(UE는 여기서 Update(0)을 부른다
    // — 호출자가 delta 0 Step을 먼저 부른다, 9.8.4절).
    if (target.activeLod != target.steppedLod) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    // 진행한 LOD가 없으면 결과가 없다(UE OutData.Remove).
    if (target.steppedLod == ClothNoLod) {
        return Result<bool>::Success(false);
    }

    // 기준 본(leader pose면 leader 본 번호)이 지금 pose 안을 가리켜야 한다(CXD25).
    int32 bone = target.data.referenceBoneIndex;
    if (input.leaderBoneMap.Size() != 0) {
        if (bone < 0 || static_cast<usize>(bone) >= input.leaderBoneMap.Size()) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        bone = input.leaderBoneMap[static_cast<usize>(bone)];
    }

    if (bone < 0 || static_cast<usize>(bone) >= input.componentSpaceTransforms.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // NaN·정규화되지 않은 회전을 결과로 내보내지 않는다(Core 합성은 회전을 정규화하지 않는다).
    const Transform3f& boneTransform = input.componentSpaceTransforms[static_cast<usize>(bone)];
    if (!input.componentToWorld.IsValid() || !boneTransform.IsValid()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const ClothSolverLod& lod = target.lods[static_cast<usize>(target.steppedLod)];
    if (auto resized = out.positions.TryResize(lod.count); !resized) {
        out.positions.Clear();
        return Result<bool>::Failure(resized.Error());
    }

    if (auto resized = out.normals.TryResize(lod.count); !resized) {
        out.positions.Clear();
        out.normals.Clear();
        return Result<bool>::Failure(resized.Error());
    }

    // 9.8.4절 1–3: 지금 pose의 기준 본 → 월드(scale 1)와 컴포넌트 상대 transform, mirrored
    // 판정이다. 본은 시뮬레이션 기준 공간과 같이 double로 정규화한다(9.8.3절).
    const Transform3d componentToWorld = input.componentToWorld.ToTransform3d();
    Transform3d current = Transform3d::MultiplyDiscardShear(
        cloth_solver::ClothWidenBone(boneTransform), componentToWorld);
    const bool mirrored = (current.scale.x * current.scale.y) * current.scale.z < 0.0;
    current.scale = Vec3d(1.0, 1.0, 1.0);
    out.transform = current.ToTransform();
    out.componentRelativeTransform = current.RelativeToDiscardShear(componentToWorld).ToTransform();

    // 9.8.4절 4–6: 시뮬레이션 때 기준 공간으로 놓는다(월드 = s × x + L). UE
    // InverseTransformPosition· InverseTransformVector처럼 회전을 다시 정규화하지 않고
    // 역회전한다(scale 1 나누기는 값을 바꾸지 않는다).
    const Transform3d& space = target.referenceSpace;
    const double scale = state.solverScale;
    const Vec3d& origin = state.solverOrigin;
    for (uint32 i = 0; i < lod.count; ++i) {
        const uint32 particle = lod.offset + i;
        const Vec3d world = scale * Vec3d(state.x[particle]) + origin;
        out.positions[i] = Vec3(space.rotation.UnrotateVector(world - space.translation));
        const Vec3 normal = Vec3(space.rotation.UnrotateVector(Vec3d(-state.normals[particle])));
        out.normals[i] = mirrored ? -normal : normal;
    }

    // 9.8.4절 7: lodMap에서 진행한 천 LOD와 같은 첫 메시 LOD, 없으면 0이다.
    const Span<const int32> lodMap = target.data.lodMap;
    for (usize meshLod = 0; meshLod < lodMap.Size(); ++meshLod) {
        if (lodMap[meshLod] == target.steppedLod) {
            out.lod = static_cast<int32>(meshLod);
            break;
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
