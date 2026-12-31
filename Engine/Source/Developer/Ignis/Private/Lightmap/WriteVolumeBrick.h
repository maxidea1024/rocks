#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

struct BakedVolume;
struct BakeVolumeBrick;

} // namespace rocks::ignis

namespace rocks::bake_publish {

// 색인과, 벽돌 층 가운데 색 넷을 담는 층의 texel마다 byte 수다.
inline constexpr usize VolumeColorBytes = 4;

// x가 가장 빠르고 그다음 y, z인 격자의 칸 수와 칸 번호다.
constexpr usize VolumeCellCount(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

constexpr usize VolumeCellIndex(const IntVec3& at, const IntVec3& size) noexcept {
    return static_cast<usize>(at.x) +
           static_cast<usize>(size.x) *
               (static_cast<usize>(at.y) + static_cast<usize>(size.y) * static_cast<usize>(at.z));
}

// 벽돌을 쓸 층의 첫 byte들이다. atlas 하나를 모두 담을 크기여야 한다.
struct VolumeBrickBytes {
    uint8* ambientVector = nullptr;
    uint8* shCoefficients[VolumeLightmapShLayerCount] = {};
    // BakedVolume::hasSkyLayer일 때만 쓴다.
    uint8* skyBentNormal = nullptr;
    uint8* directionalLightShadowing = nullptr;
};

// 벽돌이 덮는 색인 칸을 slot을 가리키게 쓴다. indirection은 baked.indexCells만큼의 칸이다. 벽돌은
// 거친 것부터 있으므로 차례로 부르면 고운 벽돌이 덮어쓴다.
void WriteVolumeBrickCells(const ignis::BakedVolume& baked, const ignis::BakeVolumeBrick& brick,
                           const IntVec3& slot, uint8* indirection) noexcept;

// baked.bricks[brick]의 texel을 크기가 atlasBricks(벽돌 수)인 atlas의 slot에 쓴다.
void WriteVolumeBrickTexels(const ignis::BakedVolume& baked, usize brick,
                            const IntVec3& atlasBricks, const IntVec3& slot,
                            const VolumeBrickBytes& out) noexcept;

} // namespace rocks::bake_publish
