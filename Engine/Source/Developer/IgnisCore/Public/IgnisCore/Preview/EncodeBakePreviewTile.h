#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>
#include <IgnisCore/Preview/BakePreviewTile.h>

namespace rocks::ignis {

// tile의 texel 값을 미리보기 형식으로 바꿔 out의 계수와 하늘 가림을 채운다(Docs/Design/Ignis
// 14.20.4절). 덮이지 않았거나 무효인 texel은 tile 안의 이웃으로 채운다(FindLightmapHoleSources).
// 이웃도 없으면 검다.
//
// 인자:
// - texels: out.rect의 줄 순서 값이다(ConvertLightmapTexel, 마지막 구간이면 denoise한 값).
// - hasSkyOcclusion: LightmapLayers::skyOcclusion이다.
// - out: rect를 채워 둔 tile이다.
//
// 실패: InvalidArgument(texels의 크기가 rect와 다름), OutOfMemory, splitter의 오류.
ROCKS_IGNISCORE_API ErrorCode EncodeBakePreviewTile(Span<const LightmapTexelValue> texels,
                                                    bool hasSkyOcclusion,
                                                    BakeWorkSplitter& splitter,
                                                    BakePreviewTile& out) noexcept;

} // namespace rocks::ignis
