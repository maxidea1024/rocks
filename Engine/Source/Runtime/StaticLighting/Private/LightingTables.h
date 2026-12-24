#pragma once

#include <Core/Containers/Span.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

// 굽기 결과 표의 규칙이다(LevelLightingData 헤더 주석 "테이블 규칙"). LevelLightingData와
// LightingPart가 같은 함수를 쓴다.
namespace rocks::static_lighting {

// (key, lod) 오름차순의 앞인지다.
inline bool LightmapKeyLodLess(const LightBakeKey& leftKey, uint32 leftLod,
                               const LightBakeKey& rightKey, uint32 rightLod) noexcept {
    if (leftKey != rightKey) {
        return LightBakeKeyLess(leftKey, rightKey);
    }

    return leftLod < rightLod;
}

// 표가 규칙에 맞는지다. atlases는 atlas 수다. 오류 코드는 부르는 쪽이 정한다.
bool LightingTablesValid(usize atlases, Span<const LightmapInstanceEntry> instances,
                         Span<const LightBakeLightEntry> lights,
                         Span<const VolumeLightmapEntry> volumes) noexcept;

} // namespace rocks::static_lighting
