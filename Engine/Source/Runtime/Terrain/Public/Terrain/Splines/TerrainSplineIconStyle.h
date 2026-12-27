#pragma once

namespace rocks {

// spline 도구가 보이는 점 그림의 자리와 크기다(Docs/Design/Terrain 8.12.5절). 둘 다 월드 cm고
// 지형의 scale을 받지 않는다. 기본 값은 프로젝트 설정(TerrainSettings)의 기본 값과 같다.
//
// 사용 예:
//   component.ShowForTool(selected, {settings.splineIconWorldZOffset, settings.splineIconScale});
struct TerrainSplineIconStyle {
    // 점에서 위(+Z)로 올린 높이다.
    double height = 100.0;
    // 그림의 반 크기다. 0 이하면 그림이 없다.
    double halfSize = 125.0;
};

} // namespace rocks
