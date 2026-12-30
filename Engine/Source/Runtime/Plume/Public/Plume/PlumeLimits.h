#pragma once

#include <Base/Types.h>

namespace rocks {

// 이미터 하나의 CPU 입자 상한이다(UE fx.MaxNiagaraCPUParticlesPerEmitter 기본값). PU12에서 CVar로
// 옮긴다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.6절).
inline constexpr int32 PlumeMaxCpuParticlesPerEmitter = 1000000;

// LWC tile 한 칸의 크기(cm)다(UE UE_LWC_RENDER_TILE_SIZE — Engine.Owner.LWCTile의 w 성분, 5.5절).
// 렌더러 material::MaterialDoubleTileSize와 같은 값이어야 한다. Plume은 MaterialSchema에 기대지
// 않으므로 둘을 함께 쓰는 렌더러 연결(PU6)이 같은지 시험한다.
inline constexpr float PlumeLwcTileSize = 2097152.0f;

} // namespace rocks
