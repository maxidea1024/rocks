#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

struct TerrainRegionClip;
struct TerrainRegionLayerImage;

// 높이와 weight 파일의 그림을 복사본으로 만든다(Docs/Design/Terrain 8.9.8절 "상자의 파일", 8.10.6절
// — UE ALandscapeGizmoActiveActor::Import). 높이의 값 0이 상자의 바닥, 65535가 천장이고 모든 샘플이
// 복사된 것이다. size는 상자의 크기(cm)다. layers는 복사본의 칠 layer가 그 차례로 된다. 모두 0인
// 것도 복사본에 든다.
//
// 사용 예:
//   const TerrainRegionLayerImage layers[] = {{.layerInfo = grass, .image = &weights}};
//   auto clip = MakeTerrainRegionClip(reading.image, box.size, layers);
//   if (!clip) { Log(ErrorCodeName(clip.Error())); }
//
// 오류: 그림이나 size가 바르지 않거나(size의 세 값은 0보다 커야 한다), layers의 그림이 높이와
// 크기가 다르거나, layer info가 null이거나 겹치면 InvalidArgument. 샘플이나 칠 layer가 복사본의
// 상한을 넘으면 CapacityExceeded, 할당 실패 OutOfMemory.
ROCKS_TERRAINTOOLS_API Result<SharedPtr<const TerrainRegionClip>>
MakeTerrainRegionClip(const TerrainHeightImage& image, const Vec3d& size,
                      Span<const TerrainRegionLayerImage> layers = {}) noexcept;

// 복사본의 높이를 같은 규칙으로 out에 담는다(앞 내용은 지운다). 복사되지 않은 샘플(비율 0)은 0이다.
// 오류: 복사본이 바르지 않으면 InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_TERRAINTOOLS_API Result<void> ReadTerrainRegionHeights(const TerrainRegionClip& clip,
                                                             TerrainHeightImage& out) noexcept;
// 복사본의 칠 layer 하나의 weight를 out에 담는다(앞 내용은 지운다). 복사되지 않은 샘플은 0이다.
// 오류: 복사본이 바르지 않으면 InvalidArgument, 그 layer가 없으면 NotFound, 할당 실패 OutOfMemory.
ROCKS_TERRAINTOOLS_API Result<void> ReadTerrainRegionWeights(const TerrainRegionClip& clip,
                                                             const AssetId& layerInfo,
                                                             TerrainWeightImage& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
