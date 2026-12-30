#include "PolyteVoxelCode.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Shared/PolyteLayout.h>

#include "PolyteBitWriter.h"

namespace rocks::polyte_build {

using namespace polyte_layout;

static_assert(PolyteClusterMaxBricks == PolyteLayoutMaxBricks);
static_assert(PolyteClusterMaxVoxels == PolyteLayoutMaxVoxels);

uint32 ClusterVoxelLimit(const PolyteVertexFormat& format) noexcept {
    // 속성 말고 cluster가 쓰는 가장 많은 word다: 머리, UV 범위, 섹션 표, brick, 본 목록과
    // brick마다의 본 번호.
    constexpr uint32 Fixed =
        PolytePageHeaderWords + PolyteClusterWords + PolyteLayoutMaxUvChannels * PolyteUvInfoWords +
        PolyteClusterMaxSections + PolyteBrickHeaderWords +
        PolyteLayoutMaxBricks * PolyteBrickWords + PolyteLayoutMaxBones / PolyteBonesPerWord +
        PolyteLayoutMaxBricks * PolyteLayoutMaxBoneIndexBits / 32;
    const uint32 bits = PolyteLayoutMaxNormalBits * 2 +
                        (format.colors ? PolyteVertexFormat::ColorValues * 8 : 0) +
                        format.texCoordChannels * PolyteVertexFormat::UvValues * PolyteUvValueBits +
                        PolyteVoxelShapeBits * 2;
    return math::Min((PolyteRootPageWords - Fixed) * 32 / bits, PolyteClusterMaxVoxels);
}

void MeasureBricks(const PolyteClusterSet& set, const PolyteCluster& cluster,
                   ClusterCode& out) noexcept {
    const Span<const PolyteBrick> bricks = set.Bricks(cluster);
    int32 lows[3] = {bricks[0].x, bricks[0].y, bricks[0].z};
    uint32 lastBone = 0;
    for (const PolyteBrick& brick : bricks) {
        lows[0] = math::Min(lows[0], brick.x);
        lows[1] = math::Min(lows[1], brick.y);
        lows[2] = math::Min(lows[2], brick.z);
        lastBone = math::Max(lastBone, uint32{brick.bone});
        if (set.format.influences != 0) {
            out.bones.Add(brick.bone);
        }
    }

    for (uint32 axis = 0; axis < 3; ++axis) {
        out.positionMin.axis[axis] = lows[axis];
    }

    out.boxMin = cluster.boxMin;
    out.boxMax = cluster.boxMax;
    out.positionWords = PolyteBrickHeaderWords + cluster.brickCount * PolyteBrickWords;
    if (set.format.influences != 0) {
        out.influences = 1;
        out.boneIndexBits = BitsForRange(lastBone);
        out.skinWords =
            BoneWords(out.bones) + WordsForBits(uint64{cluster.brickCount} * out.boneIndexBits);
    }
}

void WriteBricks(const PolyteClusterSet& set, const PolyteCluster& cluster, const ClusterCode& code,
                 Span<uint32> words) noexcept {
    words[0] = platform::BitCast<uint32>(cluster.voxelSize);
    usize at = PolyteBrickHeaderWords;
    for (const PolyteBrick& brick : set.Bricks(cluster)) {
        uint32 last[3] = {};
        for (uint32 cell = 0; cell < 64; ++cell) {
            if ((brick.mask >> cell & 1) != 0) {
                last[0] = math::Max(last[0], cell % 4);
                last[1] = math::Max(last[1], cell / 4 % 4);
                last[2] = math::Max(last[2], cell / 16);
            }
        }

        const uint32 x = static_cast<uint32>(brick.x - code.positionMin.axis[0]);
        const uint32 y = static_cast<uint32>(brick.y - code.positionMin.axis[1]);
        const uint32 z = static_cast<uint32>(brick.z - code.positionMin.axis[2]);
        words[at] = static_cast<uint32>(brick.mask);
        words[at + 1] = static_cast<uint32>(brick.mask >> 32);
        words[at + 2] = x | (y << PolyteBrickPlaceShift);
        words[at + 3] = z | (brick.firstVoxel << PolyteBrickFirstVoxelShift);
        for (uint32 axis = 0; axis < 3; ++axis) {
            words[at + 3] |= last[axis] << (PolyteBrickSizeShift + axis * PolyteBrickSizeBits);
        }

        at += PolyteBrickWords;
    }
}

void WriteBrickBones(const PolyteClusterSet& set, const PolyteCluster& cluster,
                     const ClusterCode& code, Span<uint32> words) noexcept {
    BitWriter bits(words);
    for (const PolyteBrick& brick : set.Bricks(cluster)) {
        bits.Put(brick.bone, code.boneIndexBits);
    }
}

} // namespace rocks::polyte_build
