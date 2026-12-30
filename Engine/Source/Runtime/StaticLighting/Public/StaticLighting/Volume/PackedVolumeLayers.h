#pragma once

#include <Base/Types.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLighting/Volume/VolumeLightmapData.h>

namespace rocks {

// 스트리밍 셀의 볼륨은 벽돌 층을 bulk 하나에 이어 둔다(Docs/Design/Ignis 14.17.7절). 이은 차례는
// ambient, SH 여섯, bent normal, directional 가림이고, 빈 층은 건너뛴다. 층마다의 크기는
// VolumeLightmapData의 벽돌 atlas 차원과 형식이 정하므로 자리를 따로 적지 않는다.

// 잇는 층의 수다.
inline constexpr usize PackedVolumeLayerCount = VolumeLightmapShLayerCount + 3;

// 이은 차례로 index번째 층이다(PackedVolumeLayerCount 미만).
inline const VolumeLightmapLayer& PackedVolumeLayer(const VolumeLightmapData& data,
                                                    usize index) noexcept {
    if (index == 0) {
        return data.ambientVector;
    }

    if (index <= VolumeLightmapShLayerCount) {
        return data.shCoefficients[index - 1];
    }

    return index == VolumeLightmapShLayerCount + 1 ? data.skyBentNormal
                                                   : data.directionalLightShadowing;
}

inline VolumeLightmapLayer& PackedVolumeLayer(VolumeLightmapData& data, usize index) noexcept {
    return const_cast<VolumeLightmapLayer&>(
        PackedVolumeLayer(static_cast<const VolumeLightmapData&>(data), index));
}

} // namespace rocks
