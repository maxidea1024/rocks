#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Platform/PlatformMath.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <Shared/PolyteLayout.h>
#include <TestSupport/Test.h>

// voxel cluster 하나를 담은 page를 손으로 만든다. 칸, 섹션, 본을 시험이 그대로 정할 수 있다
// (Docs/Design/Polyte 10.4절).
namespace rocks::polyte_voxel_test {

namespace layout = polyte_layout;

// 채운 칸이 모두인 brick이다.
inline constexpr uint64 FullBrick = ~uint64{0};

struct TestBrick {
    uint64 mask = FullBrick;
    int32 min[3] = {};
    // 앞 brick의 섹션보다 작으면 안 된다(0–2).
    uint32 section = 0;
    uint32 bone = 0;
    // 모든 칸의 가림이다.
    uint8 coverage = 255;
};

struct TestVoxels {
    float size = 10.0f;
    // brick마다 본 하나를 적는다.
    bool skinned = false;
    // 가림을 적는다. 아니면 모든 칸이 다 가린다.
    bool coverage = false;
};

// 본의 bit 수다(본 번호는 16보다 작다).
inline constexpr uint32 TestBoneBits = 4;

inline uint32 VoxelsOf(const TestBrick& brick) noexcept {
    return static_cast<uint32>(platform::PlatformMath::PopCount64(brick.mask));
}

// value의 아래 count bit를 place word의 bit번째부터 적는다.
inline void PutBits(Array<uint32>& page, usize place, uint32 bit, uint32 value, uint32 count) {
    for (uint32 index = 0; index < count; ++index, ++bit) {
        page[place + bit / 32] |= (value >> index & 1) << (bit % 32);
    }
}

// page의 word를 out에 적는다. cluster 자리는 0이다.
inline void BuildVoxelPage(const TestVoxels& settings, Span<const TestBrick> bricks,
                           Array<uint32>& out) {
    using namespace layout;

    REQUIRE(!bricks.IsEmpty() && bricks.Size() <= PolyteLayoutMaxBricks);
    int32 low[3] = {bricks[0].min[0], bricks[0].min[1], bricks[0].min[2]};
    uint32 voxels = 0;
    uint32 ranges[3] = {};
    uint32 bones = 0;
    for (const TestBrick& brick : bricks) {
        voxels += VoxelsOf(brick);
        bones |= 1u << brick.bone;
        ++ranges[brick.section];
        for (uint32 axis = 0; axis < 3; ++axis) {
            low[axis] = math::Min(low[axis], brick.min[axis]);
        }
    }

    const uint32 count = static_cast<uint32>(bricks.Size());
    const uint32 stride = PolyteMinNormalBits * 2 + (settings.coverage ? PolyteVoxelShapeBits : 0u);
    const uint32 brickPlace = PolytePageHeaderWords + PolyteClusterWords;
    const uint32 attributePlace = brickPlace + PolyteBrickHeaderWords + count * PolyteBrickWords;
    const uint32 skinPlace = attributePlace + (voxels * stride + 31) / 32;
    const uint32 boneCount = static_cast<uint32>(platform::PlatformMath::PopCount64(bones));
    const uint32 influencePlace = skinPlace + (boneCount + 1) / PolyteBonesPerWord;
    const uint32 end =
        settings.skinned ? influencePlace + (count * TestBoneBits + 31) / 32 : skinPlace;
    out.Clear();
    // 디코더는 bit를 word 둘에서 읽으므로 뒤에 하나를 더 둔다.
    REQUIRE(out.TryResize(end + 1));
    out[PolytePageClusterCount] = 1;
    out[PolytePageVersion] = PolyteLayoutVersion;

    uint32* const header = &out[PolytePageHeaderWords];
    header[PolyteClusterVertexWord] =
        brickPlace | PolyteVoxels | (settings.coverage ? PolyteVoxelCoverage : 0u);
    header[PolyteClusterTriangleWord] = voxels | (count - 1) << PolyteTriangleCountShift;
    header[PolyteClusterAttributeWord] = attributePlace | stride << PolyteAttributeBitsShift;
    if (settings.skinned) {
        header[PolyteClusterTriangleWord] |= boneCount << PolyteBoneCountShift;
        header[PolyteClusterFlagsWord] = skinPlace << PolyteSkinPlaceShift |
                                         1u << PolyteInfluenceCountShift |
                                         TestBoneBits << PolyteBoneIndexBitsShift;
    }

    header[PolyteClusterPrecisionWord] = PolyteMinNormalBits << PolyteNormalBitsShift;
    header[PolyteClusterColorMin] = ~0u;
    // 빈 섹션을 건너뛰고 구간을 앞으로 모은다.
    uint32 used = 0;
    for (uint32 section = 0; section < 3; ++section) {
        if (ranges[section] != 0) {
            header[PolyteClusterSectionWord] |= section << (used * PolyteInlineSectionShift);
            header[PolyteClusterSectionLengthWord] |=
                used < 2 ? ranges[section] << (used * PolyteInlineLengthShift) : 0u;
            ++used;
        }
    }

    for (uint32 axis = 0; axis < 3; ++axis) {
        header[PolyteClusterPositionMin + axis] = static_cast<uint32>(low[axis]);
    }

    out[brickPlace] = platform::BitCast<uint32>(settings.size);
    uint32 voxel = 0;
    for (uint32 index = 0; index < count; ++index) {
        const TestBrick& brick = bricks[index];
        uint32 last[3] = {};
        for (uint32 cell = 0; cell < 64; ++cell) {
            if ((brick.mask >> cell & 1) != 0) {
                last[0] = math::Max(last[0], cell % 4);
                last[1] = math::Max(last[1], cell / 4 % 4);
                last[2] = math::Max(last[2], cell / 16);
            }
        }

        uint32* const words = &out[brickPlace + PolyteBrickHeaderWords + index * PolyteBrickWords];
        words[0] = static_cast<uint32>(brick.mask);
        words[1] = static_cast<uint32>(brick.mask >> 32);
        words[2] = static_cast<uint32>(brick.min[0] - low[0]) |
                   static_cast<uint32>(brick.min[1] - low[1]) << PolyteBrickPlaceShift;
        words[3] = static_cast<uint32>(brick.min[2] - low[2]) | last[0] << PolyteBrickSizeShift |
                   last[1] << (PolyteBrickSizeShift + PolyteBrickSizeBits) |
                   last[2] << (PolyteBrickSizeShift + PolyteBrickSizeBits * 2) |
                   voxel << PolyteBrickFirstVoxelShift;
        for (uint32 step = 0; settings.coverage && step < VoxelsOf(brick); ++step) {
            PutBits(out, attributePlace, (voxel + step) * stride + PolyteMinNormalBits * 2,
                    brick.coverage, PolyteVoxelShapeBits);
        }

        voxel += VoxelsOf(brick);
        if (settings.skinned) {
            PutBits(out, influencePlace, index * TestBoneBits, brick.bone, TestBoneBits);
        }
    }

    uint32 listed = 0;
    for (uint32 bone = 0; settings.skinned && bone < 1u << TestBoneBits; ++bone) {
        if ((bones >> bone & 1) != 0) {
            PutBits(out, skinPlace, listed * PolyteBoneListShift, bone, PolyteBoneListShift);
            ++listed;
        }
    }
}

} // namespace rocks::polyte_voxel_test
