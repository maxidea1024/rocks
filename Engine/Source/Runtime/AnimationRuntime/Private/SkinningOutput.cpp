#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/MorphTargetWeights.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkinningMatrices.h>
#include <AnimationRuntime/SkinningMatrixHistory.h>
#include <AnimationRuntime/SocketTransform.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedMorphTarget.h>
#include <string.h>

namespace rocks {

namespace {

// 행렬의 이동 행 시작 원소다.
constexpr usize SkinningTranslationRow = 12;

// 본 b의 skinning 전 행렬 C(b)다(9.2절 2 — 숨은 본은 가장 가까운 보이는 조상의 이동만).
Mat4 SkinningBoneMatrix(const PoseSkeleton& skeleton, Span<const Transform3f> component,
                        Span<const BoneVisibility> visibility, uint32 bone) noexcept {
    uint32 source = bone;
    bool collapsed = false;
    while (!visibility.IsEmpty() && visibility[source] != BoneVisibility::Visible) {
        const int32 parent = skeleton.ParentIndex(source);
        if (parent < 0) {
            break;
        }

        source = static_cast<uint32>(parent);
        collapsed = true;
    }

    const Mat4 matrix = component[source].ToMatrix();
    if (!collapsed) {
        return matrix;
    }

    // UE ApplyScale(0): 3×3을 0으로, 이동 행은 그대로.
    Mat4 folded = Mat4::Identity();
    for (usize element = 0; element < SkinningTranslationRow; ++element) {
        folded.m[element] = 0.0f;
    }

    folded.m[SkinningTranslationRow] = matrix.m[SkinningTranslationRow];
    folded.m[SkinningTranslationRow + 1] = matrix.m[SkinningTranslationRow + 1];
    folded.m[SkinningTranslationRow + 2] = matrix.m[SkinningTranslationRow + 2];
    folded.m[SkinningTranslationRow + 3] = 1.0f;
    return folded;
}

} // namespace

Transform3f SocketComponentTransform(const PoseSkeleton& skeleton,
                                     Span<const Transform3f> component, uint32 socket) noexcept {
    ROCKS_ASSERT(socket < skeleton.Sockets().Size());
    ROCKS_ASSERT(component.Size() == skeleton.BoneCount());
    const PoseSocket& entry = skeleton.Sockets()[socket];
    if (entry.bone < 0) {
        return Transform3f::Identity();
    }

    return Transform3f::MultiplyDiscardShear(entry.local,
                                             component[static_cast<usize>(entry.bone)]);
}

void ComputeSkinningMatrices(const PoseSkeleton& skeleton, Span<const Transform3f> component,
                             Span<const uint8> inverseBindMatrices, Span<const uint16> boneMap,
                             Span<const BoneVisibility> visibility,
                             Span<SkinningMatrix> out) noexcept {
    const uint32 meshBones = skeleton.RawBoneCount();
    ROCKS_ASSERT(out.Size() == boneMap.Size());
    ROCKS_ASSERT(component.Size() == skeleton.BoneCount());
    ROCKS_ASSERT(inverseBindMatrices.Size() == meshBones * SkinnedInverseBindMatrixBytes);
    ROCKS_ASSERT(visibility.IsEmpty() || visibility.Size() == meshBones);
    for (usize index = 0; index < boneMap.Size(); ++index) {
        const uint32 bone = boneMap[index];
        ROCKS_ASSERT(bone < meshBones);
        Mat4 inverseBind;
        static_assert(sizeof(inverseBind.m) == SkinnedInverseBindMatrixBytes);
        memcpy(inverseBind.m, inverseBindMatrices.Data() + bone * SkinnedInverseBindMatrixBytes,
               SkinnedInverseBindMatrixBytes);
        const Mat4 skinning =
            inverseBind * SkinningBoneMatrix(skeleton, component, visibility, bone);
        SkinningMatrix& target = out[index];
        for (int column = 0; column < SkinningMatrixColumns; ++column) {
            for (int row = 0; row < SkinningMatrixColumnFloats; ++row) {
                target.columns[column][row] = skinning.At(row, column);
            }
        }
    }
}

SkinningMatrixHistory::SkinningMatrixHistory(Allocator& allocator) noexcept
    : current_(allocator), previous_(allocator) {
}

Result<void> SkinningMatrixHistory::BeginFrame(uint32 boneCount, uint64 layoutKey,
                                               uint64 frame) noexcept {
    // 돌리기 전에 두 배열 용량을 잡는다(실패면 그대로).
    if (auto reserved = current_.TryEnsureCapacity(boneCount); !reserved) {
        return reserved;
    }

    if (auto reserved = previous_.TryEnsureCapacity(boneCount); !reserved) {
        return reserved;
    }

    const bool continuous =
        hasFrame_ && current_.Size() == boneCount && layoutKey_ == layoutKey && frame_ + 1 == frame;
    Array<SkinningMatrix> older = Move(previous_);
    previous_ = Move(current_);
    current_ = Move(older);
    const bool resized = current_.TryResize(boneCount).IsOk();
    ROCKS_ASSERT(resized);
    previousValid_ = continuous && !invalidateRequested_;
    layoutKey_ = layoutKey;
    frame_ = frame;
    inFrame_ = true;
    return Result<void>::Success();
}

Span<SkinningMatrix> SkinningMatrixHistory::RewritePrevious() noexcept {
    ROCKS_ASSERT(inFrame_);
    if (invalidateRequested_) {
        return {};
    }

    // BeginFrame이 이전 용량을 현재 길이만큼 잡았다.
    const bool resized = previous_.TryResize(current_.Size()).IsOk();
    ROCKS_ASSERT(resized);
    previousValid_ = true;
    return previous_.View();
}

void SkinningMatrixHistory::EndFrame() noexcept {
    previousCopied_ = !previousValid_;
    if (!previousValid_) {
        const bool resized = previous_.TryResize(current_.Size()).IsOk();
        ROCKS_ASSERT(resized);
        for (usize index = 0; index < current_.Size(); ++index) {
            previous_[index] = current_[index];
        }
    }

    previousValid_ = true;
    invalidateRequested_ = false;
    hasFrame_ = true;
    inFrame_ = false;
}

void SkinningMatrixHistory::ReopenFrame() noexcept {
    ROCKS_ASSERT(hasFrame_ && !inFrame_);
    // 이전이 이번 현재의 복사였거나 끝낸 뒤 무효 요청이 왔으면 EndFrame이 다시 채운다.
    previousValid_ = !previousCopied_ && !invalidateRequested_;
    inFrame_ = true;
}

void SkinningMatrixHistory::Clear() noexcept {
    ROCKS_ASSERT(!inFrame_);
    current_.Clear();
    previous_.Clear();
    layoutKey_ = 0;
    frame_ = 0;
    previousValid_ = false;
    invalidateRequested_ = false;
    hasFrame_ = false;
    previousCopied_ = false;
}

void MarkMorphDrivenTargets(Span<const SkinnedMorphTarget> targets, Span<const Name> morphCurves,
                            Span<bool> driven) noexcept {
    ROCKS_ASSERT(driven.Size() == targets.Size());
    for (usize index = 0; index < targets.Size(); ++index) {
        driven[index] = false;
        for (const Name name : morphCurves) {
            if (name == targets[index].name) {
                driven[index] = true;
                break;
            }
        }
    }
}

void ComputeMorphTargetWeights(const CurveSet& curves, Span<const SkinnedMorphTarget> targets,
                               Span<const bool> driven, float maxBlendWeight,
                               Span<float> weights) noexcept {
    ROCKS_ASSERT(driven.Size() == targets.Size() && weights.Size() == targets.Size());
    for (usize index = 0; index < targets.Size(); ++index) {
        weights[index] = 0.0f;
        if (!driven[index] || !curves.Contains(targets[index].name)) {
            continue;
        }

        const float value = curves.Get(targets[index].name);
        if (math::Abs(value) > MorphTargetMinBlendWeight) {
            weights[index] = math::Clamp(value, -maxBlendWeight, maxBlendWeight);
        }
    }
}

} // namespace rocks
