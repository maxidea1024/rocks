#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeRowRange.h>
#include <IgnisCore/Lightmap/LightmapLayers.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>

namespace rocks::ignis {

// 이웃보다 훨씬 밝은 texel을 이웃의 중앙값으로 바꾼다(Docs/Design/Ignis 14.15.4절 — UE GPU
// Lightmass SimpleFireflyFilter). 할당 하나의 줄 rows만 out에 쓴다.
//
// 5 × 5 창의 덮인 texel(자기 포함) 가운데 75%보다 많은 것보다 1.01배 이상 밝으면, 밝기 순서로
// 가운데 texel의 값을 쓴다. 색과 방향을 함께 바꾼다. HQ·LQ는 색의 휘도로, 하늘 가림은 길이로 따로
// 판정한다. 덮이지 않은 texel은 그대로 옮긴다. LQ가 SameAsHigh면 HQ의 결과를 복사한다.
//
// source와 out은 width × height(줄 순서)이고 서로 다른 메모리여야 한다. source만 읽으므로 줄을
// 나눠 함께 불러도 되고 순서가 결과를 바꾸지 않는다.
//
// 예:
//   RemoveLightmapFireflies(source, width, height, BakeRowRange{0, height}, layers, out);
//
// 실패: InvalidArgument(크기가 width × height와 다름, 줄 구간이 밖으로 나감).
ROCKS_IGNISCORE_API Result<void> RemoveLightmapFireflies(Span<const LightmapTexelValue> source,
                                                         uint32 width, uint32 height,
                                                         BakeRowRange rows,
                                                         const LightmapLayers& layers,
                                                         Span<LightmapTexelValue> out) noexcept;

} // namespace rocks::ignis
