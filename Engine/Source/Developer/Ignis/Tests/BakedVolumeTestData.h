#pragma once

#include <Core/Math/RandomStream.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>
#include <IgnisCore/Volume/BakedVolume.h>
#include <TestSupport/Test.h>

// 볼륨 라이트맵을 손으로 만드는 시험 지원이다(공개 헤더가 아니다).
namespace rocks::baked_volume_test {

// baked의 색인을 단계 0까지 나눈 벽돌을 넣는다. 단계 0은 아래 fineCells칸에만 있고 그
// Level은 levelAt(칸)이다. 더 거친 벽돌의 Level은 0이다.
template <class LevelAt>
void AddTestBricks(ignis::BakedVolume& baked, int32 fineCells, const LevelAt& levelAt) noexcept {
    for (uint32 step = ignis::BakeVolumeStepCount; step-- > 0;) {
        const int32 stride = ignis::BakeVolumeBrickCells(step);
        for (int32 z = 0; z < baked.indexCells.z; z += stride) {
            for (int32 y = 0; y < baked.indexCells.y; y += stride) {
                for (int32 x = 0; x < baked.indexCells.x; x += stride) {
                    ignis::BakeVolumeBrick brick;
                    brick.cell = IntVec3(x, y, z);
                    brick.step = step;
                    if (step > 0 || z < fineCells) {
                        brick.level = step > 0 ? 0 : levelAt(brick.cell);
                        CHECK(baked.bricks.TryPushBack(brick));
                    }
                }
            }
        }
    }
}

// 벽돌마다 텍셀을 seed로 정한 값으로 채운다.
inline void FillTestTexels(ignis::BakedVolume& baked, uint32 seed) noexcept {
    RandomStream random(seed);
    const auto next = [&]() noexcept { return static_cast<uint8>(random.NextUInt32Below(256)); };
    const auto color = [&]() noexcept {
        const uint8 r = next();
        const uint8 g = next();
        const uint8 b = next();
        const uint8 a = next();
        return Color(r, g, b, a);
    };
    CHECK(baked.texels.TryResize(baked.bricks.Size() * ignis::BakedVolumeBrickTexels));
    for (VolumeLightmapTexel& texel : baked.texels) {
        const float r = random.NextFloat01();
        const float g = random.NextFloat01();
        const float b = random.NextFloat01();
        texel.ambient = Float3Packed::FromVector(Vec3(r, g, b));
        for (Color& coefficient : texel.shCoefficients) {
            coefficient = color();
        }

        texel.skyBentNormal = baked.hasSkyLayer ? color() : Color(0, 0, 0, 0);
        texel.directionalLightShadowing = next();
    }
}

} // namespace rocks::baked_volume_test
