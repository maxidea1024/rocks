#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <TerrainTools/Merge/TerrainWeightBlendMode.h>

namespace rocks {

// weight 병합에서 edit layer 하나가 칠 layer 하나에 주는 입력이다(Docs/Design/Terrain 5.3절 3).
// 평면은 병합할 정점 수와 같은 길이이고 병합 함수가 부르는 동안 살아 있어야 한다(빌려 쓴다).
//
// - weights: 8 bit weight. 비어 있으면 이 edit layer는 그 칠 layer에 weight 0이다.
// - alpha: alpha·섞기 표지 평면(TerrainAlphaCodec — UE PackWeightAlpha). 비어 있으면 alpha 1·표지
//   Additive다. weights가 비어 있으면 alpha도 비어 있어야 한다.
// - blendMode: 섞기 방식. 구멍 layer는 늘 Additive·edit layer alpha 1로 섞인다. Excluded와
//   Replace는 구멍에서도 그 뜻대로다. Replace는 weights가 있고 alpha가 없어야 한다.
struct TerrainWeightMergePlane {
    Span<const uint8> weights;
    Span<const uint16> alpha;
    TerrainWeightBlendMode blendMode = TerrainWeightBlendMode::Additive;
};

} // namespace rocks
