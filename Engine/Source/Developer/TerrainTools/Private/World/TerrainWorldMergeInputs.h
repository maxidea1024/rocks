#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergePlane.h>

namespace rocks {

class TerrainInfo;
class TerrainPaintLayerSource;
struct TerrainComponentEditData;
struct TerrainEditLayerData;
struct TerrainWorldEditLayer;

// 병합 입력 만들기다(Docs/Design/Terrain 2.7절 TN2d1·5.5절 TN2d2b2 "병합 처리와 나눠 쓰기"). World
// 병합 처리(TerrainWorldMerge)와 edit layer Collapse가 같은 함수로 입력을 만들어, 같은 입력이면
// 같은 결과를 낸다. 에디터 데이터 빌드에만 있다.

// entries의 weight 평면 layerInfo와 patched(패치가 바꾸는 칠 layer)의 합집합을 칠 layer 목록
// 순서(info의 칠 layer 순서, 목록에 없는 것은 그 뒤 AssetId 순)로 out에 둔다(먼저 비운다). null은
// 데이터를 저장하지 않는 layer(15.3절)이고 건너뛴다. 실패는 할당 오류다.
Result<void> TerrainWorldOrderPaintLayers(const TerrainInfo& info,
                                          Span<const TerrainEditLayerData* const> entries,
                                          Span<const AssetId> patched,
                                          Array<AssetId>& out) noexcept;

// ids의 섞기 값을 소스에서 찾아 ids 순서로 out에 둔다(먼저 비운다). 소스에 없으면 그 오류, 값이
// 맞지 않으면(layerInfo가 다름·구멍 마커가 구멍 layer id와 맞지 않음 — 틀리면 구멍이 빼기·edit
// layer alpha로 섞인다) InvalidArgument이고, 둘 다 지형·칠 layer·칸 키(key) Error 로그다. 할당
// 실패는 그 오류이고 로그가 없다(부르는 쪽이 남긴다).
ErrorCode TerrainWorldFindPaintBlends(const Guid& terrainGuid, IntVec2 key,
                                      TerrainPaintLayerSource& paintLayers, Span<const AssetId> ids,
                                      Array<TerrainPaintLayerBlend>& out) noexcept;

// component의 layer 데이터를 entry에 둔다. 데이터를 저장하지 않는 layer는 null이다. 저장하는데
// 없으면 InvalidArgument다(묶음 열기가 확인했으므로 오지 않는다).
ErrorCode TerrainWorldFindEntry(const TerrainComponentEditData& data,
                                const TerrainWorldEditLayer& layer,
                                const TerrainEditLayerData*& entry) noexcept;

// edit layer 하나의 높이 병합 입력이다(alpha·섞기 방식·보임은 layer 상태 — Collapse는 받은 뒤
// visible을 켠다). Additive가 아닌 layer에 height alpha 평면이 없으면(새로 만든 spline layer)
// zeroAlpha(alpha 0 평면 — 처음 필요할 때 vertexCount로 만든다)를 읽는다. 실패는 zeroAlpha 할당
// 오류다. 돌려준 입력은 entry·zeroAlpha 평면을 가리키므로 그 둘이 바뀌기 전에만 쓴다.
Result<TerrainHeightMergeLayer> TerrainWorldHeightInput(const TerrainWorldEditLayer& layer,
                                                        const TerrainEditLayerData& entry,
                                                        usize vertexCount,
                                                        Array<uint16>& zeroAlpha) noexcept;

// edit layer 하나의 weight 병합 입력이다. row(ids 수)에 칠 layer마다 그 평면(없으면 빈 weight —
// 값 0)과 섞기 방식(그 layer의 빼기 목록에 있으면 Subtractive, 아니면 Additive — 구멍 layer는
// 병합이 늘 Additive·alpha 1로 섞는다)을 채운다. alpha·보임은 layer 상태다. 돌려준 입력은 row·entry
// 평면을 가리킨다.
TerrainWeightMergeLayer TerrainWorldWeightInput(const TerrainWorldEditLayer& layer,
                                                const TerrainEditLayerData& entry,
                                                Span<const AssetId> ids,
                                                Span<TerrainWeightMergePlane> row) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
