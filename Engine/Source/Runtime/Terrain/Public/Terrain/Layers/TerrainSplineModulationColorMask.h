#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// spline 감쇠 변조 텍스처에서 읽을 채널이다(Docs/Design/Terrain 2.6절·6.4절 — UE
// ESplineModulationColorMask, LandscapeLayerInfoObject.h:47–53). 칠 layer 정의(TerrainLayerInfo)의
// 에디터 전용 필드이고 spline 래스터(TN12)가 읽는다. 기본은 Red다.
//
// 사용 예: info.splineFalloffModulationColorMask = TerrainSplineModulationColorMask::Alpha;
ROCKS_ENUM()
enum class TerrainSplineModulationColorMask : uint8 {
    Red,
    Green,
    Blue,
    Alpha
};

} // namespace rocks
