#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Volume/BakeVolumeBrick.h>
#include <IgnisCore/Volume/BakedVolumeKey.h>
#include <StaticLighting/Volume/VolumeLightmapTexel.h>

namespace rocks::ignis {

// 벽돌 한 변의 texel 수다. 표본 네 칸에 이웃과 맞춘 가장자리 하나를 더한 것이다.
inline constexpr int32 BakedVolumeBrickSize = BakeVolumeBrickSize + 1;
inline constexpr uint32 BakedVolumeBrickTexels = 125;

// 후처리를 마친 볼륨 라이트맵이다(Docs/Design/Ignis 14.18.7절). 게시가 Level마다 나누고 색인과 벽돌
// 배치를 만든다. 색인은 벽돌을 거친 것부터 덮어쓴 것이다.
struct BakedVolume {
    explicit BakedVolume(Allocator& allocator) noexcept : bricks(allocator), texels(allocator) {
    }

    BakedVolumeKey key;
    // 볼륨의 낮은 쪽 끝에 있는 표본점의 world 격자 번호와 가장 고운 표본 간격(cm)이다.
    BakeVolumeGridPoint first;
    double cellSize = 0.0;
    // 볼륨의 두 끝이다(world cm). 저장하는 범위이고, 원점이 다른 굽기와도 bit까지 같다.
    Vec3d WorldMinimum() const noexcept {
        return BakeVolumeWorldPoint(first, cellSize);
    }

    Vec3d WorldMaximum() const noexcept {
        const IntVec3 samples = indexCells * BakeVolumeBrickSize;
        return BakeVolumeWorldPoint(
            BakeVolumeGridPoint{first.x + samples.x, first.y + samples.y, first.z + samples.z},
            cellSize);
    }

    // 색인의 칸 수다. 칸 하나는 가장 고운 벽돌 하나다.
    IntVec3 indexCells;
    // 하늘 가림 층이 있는지다. 없으면 texel의 skyBentNormal은 뜻이 없고 0이다.
    bool hasSkyLayer = false;
    // (단계 내림차순, 칸 z, y, x) 순서다.
    Array<BakeVolumeBrick> bricks;
    // 벽돌마다 BakedVolumeBrickTexels개다. x가 가장 빠르고 그다음 y, z다.
    Array<VolumeLightmapTexel> texels;
    // 후처리 앞의 무효 표본, 벽 속에 묻혀 뺀 벽돌, 부모와 값이 같아 거둔 벽돌의 수다.
    uint32 invalidSamples = 0;
    uint32 buriedBricks = 0;
    uint32 trimmedBricks = 0;
};

} // namespace rocks::ignis
