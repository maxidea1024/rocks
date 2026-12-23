#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>

namespace rocks::ignis {

// 할당의 테두리 1 texel을 바로 안쪽 값으로 채운다(Docs/Design/Ignis 10.4·14.15.8절 — UE
// PadTextureMapping). 모서리는 안쪽 모서리의 값이다. 덮음도 함께 옮긴다. atlas에서 이웃 할당의 값이
// bilinear로 섞이지 않게 한다.
//
// 한 변이 2 이하인 할당은 테두리가 없으므로 그대로 둔다.
//
// 실패: InvalidArgument(크기가 width × height와 다름).
ROCKS_IGNISCORE_API Result<void> PadLightmapBorder(Span<LightmapTexelValue> texels, uint32 width,
                                                   uint32 height) noexcept;

// 정적 그림자 채널 하나에 같은 일을 한다. 값은 BakeShadowUnitData::channels의 것이다.
ROCKS_IGNISCORE_API Result<void> PadLightmapBorder(Span<float> values, uint32 width,
                                                   uint32 height) noexcept;

} // namespace rocks::ignis
