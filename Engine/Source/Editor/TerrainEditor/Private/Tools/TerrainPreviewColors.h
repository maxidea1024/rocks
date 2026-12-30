#pragma once

#include <Base/Types.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks {

// 지형 크기를 미리 보이는 선의 색이다(Docs/Design/Terrain 7.9.4절과 8.9.8절). UE
// LandscapeEdModeComponentTools.cpp:2047과 2536의 색(선형)을 sRGB 8비트로 바꾼 값이다.
struct TerrainPreviewColors {
    static constexpr uint32 Corner = render::RenderSimpleColor(255, 188, 0);
    // region의 경계도 이 색이다(UE LandscapeEdModeComponentTools.cpp:2084).
    static constexpr uint32 Edge = render::RenderSimpleColor(255, 255, 0);
    static constexpr uint32 Component = render::RenderSimpleColor(0, 237, 0);
    static constexpr uint32 Section = render::RenderSimpleColor(0, 170, 0);
    static constexpr uint32 Quad = render::RenderSimpleColor(0, 137, 0);
    // 가져올 파일 밖에 있는 component다.
    static constexpr uint32 Outside = render::RenderSimpleColor(0, 0, 237);
};

} // namespace rocks
