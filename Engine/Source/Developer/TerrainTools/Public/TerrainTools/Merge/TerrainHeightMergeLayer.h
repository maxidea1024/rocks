#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <TerrainTools/Merge/TerrainHeightBlendMode.h>

namespace rocks {

// 높이 병합에 드는 edit layer 하나의 입력이다(Docs/Design/Terrain 5.3절 2). 평면은 병합할 정점 수와
// 같은 길이이고 병합 함수가 부르는 동안 살아 있어야 한다(빌려 쓴다).
//
// - heights: layer 높이(16 bit, 32768 = 상대 0).
// - heightAlpha: LegacyAlphaBlend·AlphaBlend에 필요한 alpha·표지 평면(TerrainAlphaCodec).
//   Additive면 비워 둔다(있어도 길이도 보지 않고 읽지도 않는다).
// - alpha: edit layer 높이 alpha(UE ULandscapeEditLayerBase heightmap alpha, −1–1). 0(−0 포함)이면
//   이 layer를 건너뛴다(UE GetEnabledTargetTypeMask — 평면도 보지 않는다).
// - visible: 거짓이면 이 layer를 건너뛴다(UE와 같다 — 평면도 보지 않는다).
struct TerrainHeightMergeLayer {
    Span<const uint16> heights;
    Span<const uint16> heightAlpha;
    TerrainHeightBlendMode blendMode = TerrainHeightBlendMode::Additive;
    float alpha = 1.0f;
    bool visible = true;
};

} // namespace rocks
