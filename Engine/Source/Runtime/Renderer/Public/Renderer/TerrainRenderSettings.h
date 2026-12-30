#pragma once

#include <Base/Types.h>
#include <RenderData/RenderTerrainDesc.h>

namespace rocks::render {

// 지형 렌더 설정이다(Docs/Design/Renderer 45.2.9절 TNR1b3 — 지형 3.8절 CVar 테이블). 렌더 lane은
// 설정을 읽지 않으므로 게임 lane이 TerrainRenderSettingsFromCVars()로 만들어 장면 프레임 설정에
// 싣고, 렌더 lane이 Renderer::SetTerrainSettings로 넘긴다. 기본값은 CVar 기본값과 같다.
//
// 사용 예(게임 lane):
//   SceneFrameSettings settings;
//   settings.terrain = render::TerrainRenderSettingsFromCVars();
struct TerrainRenderSettings {
    // 렌더러 전역 강제 LOD다(terrain.forced_lod — UE render system ForcedLODOverride, −1 = 없음).
    // 0 이상이면 component 마지막 LOD로 자른다.
    int32 forcedLod = NoTerrainForcedLod;
    // 지형이 그림자를 드리우는가다(terrain.allow_shadows — UE r.AllowLandscapeShadows).
    bool allowShadows = true;
    // view LOD 블록 계산을 행 범위로 나눠 worker에 맡기는가다(terrain.async_lod_computation — UE
    // r.LandscapeUseAsyncTasksForLODComputation).
    bool asyncLodComputation = true;
    // Polyte 메시가 있는 지형 묶음을 그 메시로 그리는가다(terrain.render_polyte — UE
    // landscape.RenderNanite, 지형 16.6절).
    bool renderPolyte = true;
};

} // namespace rocks::render
