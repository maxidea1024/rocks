#include "PoseMath.h"
#include <AnimationRuntime/BoneMask.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkeletonBoneTable.h>
#include <Core/Assert.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// 마스크 본이 아닌 조상 관계를 뜻하는 깊이다(UE GetDepthBetweenBones의 INDEX_NONE).
constexpr int32 MaskNotDescendant = -1;

// bone에서 부모를 따라 ancestor까지 간 단계 수다(bone = ancestor면 0, 자손이 아니면
// MaskNotDescendant — UE FReferenceSkeleton::GetDepthBetweenBones).
int32 MaskDepthBetweenBones(const SkeletonBoneTable& table, uint32 bone, uint32 ancestor) noexcept {
    if (bone < ancestor) {
        return MaskNotDescendant;
    }

    int32 search = static_cast<int32>(bone);
    int32 depth = 0;
    while (search >= 0) {
        if (search == static_cast<int32>(ancestor)) {
            return depth;
        }

        search = table.ParentIndex(static_cast<uint32>(search));
        ++depth;
    }

    return MaskNotDescendant;
}

// out을 표 길이의 {0, 0}으로 만든다.
Result<void> ResetMaskWeights(const SkeletonBoneTable& table, Array<BoneMaskWeight>& out) noexcept {
    out.Clear();
    if (auto resized = out.TryResize(table.BoneCount()); !resized) {
        return resized;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CreateBranchMaskWeights(const SkeletonBoneTable& table,
                                     Span<const Span<const BranchFilter>> poses,
                                     Array<BoneMaskWeight>& out) noexcept {
    if (auto reset = ResetMaskWeights(table, out); !reset) {
        return reset;
    }

    const uint32 boneCount = table.BoneCount();
    for (usize poseIndex = 0; poseIndex < poses.Size(); ++poseIndex) {
        for (const BranchFilter& filter : poses[poseIndex]) {
            const int32 maskBone = table.FindBone(filter.boneName);
            if (maskBone < 0) {
                continue;
            }

            const float increasePerDepth =
                filter.blendDepth != 0 ? 1.0f / static_cast<float>(filter.blendDepth) : 1.0f;
            // 부모가 자식보다 앞이므로 마스크 본부터 끝까지만 본다.
            for (uint32 bone = static_cast<uint32>(maskBone); bone < boneCount; ++bone) {
                const int32 depth =
                    MaskDepthBetweenBones(table, bone, static_cast<uint32>(maskBone));
                if (depth == MaskNotDescendant) {
                    continue;
                }

                BoneMaskWeight& weight = out[bone];
                weight.sourceIndex = static_cast<int32>(poseIndex);
                const float increase = increasePerDepth * static_cast<float>(depth + 1);
                weight.weight = math::Clamp(weight.weight + increase, 0.0f, 1.0f);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CreateBlendMaskWeights(const SkeletonBoneTable& table,
                                    Span<const Span<const BlendMaskEntry>> masks,
                                    Array<BoneMaskWeight>& out) noexcept {
    if (auto reset = ResetMaskWeights(table, out); !reset) {
        return reset;
    }

    for (usize maskIndex = 0; maskIndex < masks.Size(); ++maskIndex) {
        for (const BlendMaskEntry& entry : masks[maskIndex]) {
            const int32 bone = table.FindBone(entry.boneName);
            if (bone < 0) {
                continue;
            }

            out[static_cast<usize>(bone)] = {static_cast<int32>(maskIndex), entry.scale};
        }
    }

    return Result<void>::Success();
}

void MapMaskWeightsToPose(const SkeletonBoneTable& table, const PoseSkeleton& poseSkeleton,
                          Span<const BoneMaskWeight> skeletonWeights,
                          Span<BoneMaskWeight> out) noexcept {
    ROCKS_ASSERT(skeletonWeights.Size() == table.BoneCount());
    ROCKS_ASSERT(out.Size() == poseSkeleton.BoneCount());
    for (uint32 bone = 0; bone < poseSkeleton.BoneCount(); ++bone) {
        int32 tableBone = -1;
        if (bone < poseSkeleton.RawBoneCount()) {
            tableBone = poseSkeleton.MeshToSkeleton(bone);
        } else {
            // 가상 본은 같은 이름의 표 가상 본이다(가상 본 이름은 스켈레톤 안에서 유일하다).
            const Name name = poseSkeleton.BoneName(bone);
            for (uint32 candidate = table.RawBoneCount(); candidate < table.BoneCount();
                 ++candidate) {
                if (table.BoneName(candidate) == name) {
                    tableBone = static_cast<int32>(candidate);
                    break;
                }
            }
        }

        ROCKS_ASSERT(tableBone < static_cast<int32>(table.BoneCount()));
        out[bone] =
            tableBone >= 0 ? skeletonWeights[static_cast<usize>(tableBone)] : BoneMaskWeight{};
    }
}

void UpdateDesiredBoneWeights(Span<const BoneMaskWeight> desired, Span<const float> poseWeights,
                              Span<BoneMaskWeight> out) noexcept {
    ROCKS_ASSERT(desired.Size() == out.Size());
    for (usize bone = 0; bone < desired.Size(); ++bone) {
        const int32 poseIndex = desired[bone].sourceIndex;
        ROCKS_ASSERT(poseIndex >= 0 && static_cast<usize>(poseIndex) < poseWeights.Size());
        const float weight = poseWeights[static_cast<usize>(poseIndex)] * desired[bone].weight;
        out[bone] = animation_runtime_detail::IsRelevantWeight(weight)
                        ? BoneMaskWeight{poseIndex, weight}
                        : BoneMaskWeight{};
    }
}

} // namespace rocks
