#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainComponentGrid.h>
#include <TerrainTools/Edit/TerrainChangePlane.h>
#include <TerrainTools/Edit/TerrainCombinedEnd.h>
#include <TerrainTools/Edit/TerrainEditAccess.h>
#include <TerrainTools/Edit/TerrainEditComponent.h>
#include <TerrainTools/Edit/TerrainEditLayerState.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

class TerrainBrushStageSet;
class TerrainChangeSink;
class TerrainPatchSet;

// component 묶음 위의 편집 데이터 읽기·쓰기 접점이다(Docs/Design/Terrain 5.5절 TN1e 세부 — UE
// FLandscapeEditDataInterface 대응). 도구·가져오기·spline·복사·붙이기·commandlet이 지형 정점 좌표
// 사각형으로 edit layer 높이·height alpha·칠 layer weight와 병합 결과를 읽고 쓴다.
//
// - 쓰기는 사각형에 걸친 component 모두에 같은 값을 쓴다(component 경계 줄의 겹친 정점이 같다).
// - 바꾸기 전에 component마다 sink에 쓰기 전 값을 넘기고(TerrainChangeRecord), 모두 성공해야
//   바꾼다. 실패한 쓰기는 아무것도 바꾸지 않는다.
// - 겹친 정점의 읽기는 sectionBase가 행 우선(y 먼저, 그다음 x)으로 가장 작은 component에서 한다.
// - 병합은 부르지 않는다(쓴 쪽이 5.3절 병합을 예약한다).
//
// 사용 예:
//   TerrainDiscardChangeSink sink;
//   const TerrainEditComponent components[] = {{IntVec2(0, 0), &left}, {IntVec2(63, 0), &right}};
//   const TerrainEditLayerState layers[] = {{standardLayerGuid}};
//   auto edit = TerrainEditData::Create(63, components, layers, sink);
//   uint16 heights[3 * 2];
//   auto written = edit.Value().WriteHeights(standardLayerGuid,
//                                            {IntVec2(62, 0), IntVec2(64, 1)}, heights);
//
// 수명: component 편집 원천(TerrainEditComponent::data)과 sink는 이 객체가 사는 동안 빌린다(묶음
// 배열 자체는 복사한다). component를 더하거나 빼거나, edit layer 목록·속성이 바뀌면 다시 만든다.
// 이동만 되고 복사는 안 된다. 병행 사용은 소유자가 막는다.
class ROCKS_TERRAINTOOLS_API TerrainEditData {
public:
    TerrainEditData(TerrainEditData&&) noexcept = default;
    TerrainEditData& operator=(TerrainEditData&&) noexcept = default;
    TerrainEditData(const TerrainEditData&) = delete;
    TerrainEditData& operator=(const TerrainEditData&) = delete;

    // 묶음을 만든다. layers는 아래가 0번이다.
    // 실패(InvalidArgument): 허용 밖 componentSizeQuads, null data, data의 component 크기가 다름,
    // sectionBase가 component 크기의 배수가 아님, sectionBase + componentSizeQuads가 int32를 넘침,
    // 같은 sectionBase 두 번, null이거나 겹친 layerGuid, 데이터를 저장하는 layer의 항목이 없거나
    // 저장하지 않는 layer(storesData 거짓)의 항목이 있는 component. data의
    // Validate 실패는 그 오류 그대로다. 할당 실패는 OutOfMemory.
    static Result<TerrainEditData> Create(int32 componentSizeQuads,
                                          Span<const TerrainEditComponent> components,
                                          Span<const TerrainEditLayerState> layers,
                                          TerrainChangeSink& sink) noexcept;

    // 사각형에 걸친 component(정점 범위 [sectionBase, sectionBase + CSQ]가 겹침 — 경계 줄을 가진
    // 이웃 포함)의 입력 번호를 행 우선 sectionBase 순서로 out에 채운다(먼저 비운다). 실패: min >
    // max는 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<void> ComponentsInRect(const TerrainVertexRect& rect, Array<int32>& out) const noexcept;

    // edit layer 높이를 읽는다. out은 사각형 정점 수이고, 어느 component에도 없는 정점은 바꾸지
    // 않는다(그 수가 결과의 skippedVertices). 실패(InvalidArgument): 모르는 layerGuid, min > max,
    // out 길이가 다름. 데이터를 저장하지 않는 layer는 Unsupported다.
    Result<TerrainEditAccess> ReadHeights(const Guid& layerGuid, const TerrainVertexRect& rect,
                                          Span<uint16> out) const noexcept;

    // edit layer height alpha를 읽는다. 평면이 없는 component는 0(alpha 0, 마커 없음)이다. 실패는
    // ReadHeights와 같다.
    Result<TerrainEditAccess> ReadHeightAlpha(const Guid& layerGuid, const TerrainVertexRect& rect,
                                              Span<uint16> out) const noexcept;

    // edit layer의 칠 layer weight를 읽는다. 평면이 없는 component는 0이다. 실패: ReadHeights와
    // 같고, null layerInfo도 InvalidArgument다.
    Result<TerrainEditAccess> ReadWeights(const Guid& layerGuid, const AssetId& layerInfo,
                                          const TerrainVertexRect& rect,
                                          Span<uint8> out) const noexcept;

    // 병합 결과 높이를 읽는다. 실패(InvalidArgument): min > max, out 길이가 다름.
    Result<TerrainEditAccess> ReadMergedHeights(const TerrainVertexRect& rect,
                                                Span<uint16> out) const noexcept;

    // 병합 결과의 칠 layer weight를 읽는다. 평면이 없는 component는 0이다. 실패:
    // ReadMergedHeights와 같고, null layerInfo도 InvalidArgument다.
    Result<TerrainEditAccess> ReadMergedWeights(const AssetId& layerInfo,
                                                const TerrainVertexRect& rect,
                                                Span<uint8> out) const noexcept;

    // 0번 layer부터 layerGuid layer까지를 component마다 TerrainMerge::MergeHeights로 병합한 높이를
    // 읽는다(합성 읽기 — 5.1절 10). 보임·alpha·섞기 방식은 layer 상태 그대로이고, alpha 섞기
    // layer에 height alpha 평면이 없으면 0 평면으로 본다. 데이터를 저장하지 않는 layer는 patches의
    // 패치로 섞고, 스크립트 brush의 결과는 stages가 있을 때만 넣는다. end는 layerGuid layer의
    // brush까지 넣는지다. World의 지형이면 TerrainWorldEdit::ReadCombinedHeights가 채워 준다. 실패:
    // ReadHeights와 같고, 병합 입력 오류(예: [−1, 1] 밖 heightAlpha)와 저장하지 않는 보이는 layer가
    // 있는데 patches가 null인 것은 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<TerrainEditAccess>
    ReadCombinedHeights(const Guid& layerGuid, const TerrainVertexRect& rect, Span<uint16> out,
                        const TerrainPatchSet* patches = nullptr,
                        const TerrainBrushStageSet* stages = nullptr,
                        TerrainCombinedEnd end = TerrainCombinedEnd::LayerData) const noexcept;

    // edit layer 높이를 쓴다. 걸친 component 모두에 쓰고, 어느 component에도 없는 정점 값은
    // 버린다. 실패(InvalidArgument — 아무것도 바꾸지 않는다): 모르는 layerGuid, 잠긴 layer,
    // supportsEditingTools가 거짓인 layer, min > max, values 길이가 다름. 데이터를 저장하지 않는
    // layer는 Unsupported다. sink 실패는 그 오류
    // 그대로(바뀐 것 없음), 할당 실패는 OutOfMemory(바뀐 것 없음).
    Result<TerrainEditAccess> WriteHeights(const Guid& layerGuid, const TerrainVertexRect& rect,
                                           Span<const uint16> values) noexcept;

    // edit layer height alpha를 쓴다. 평면이 없는 component에는 0 평면을 만든 뒤 쓴다. 실패:
    // WriteHeights와 같고, heightBlendMode가 Additive인 layer도 InvalidArgument다.
    Result<TerrainEditAccess> WriteHeightAlpha(const Guid& layerGuid, const TerrainVertexRect& rect,
                                               Span<const uint16> values) noexcept;

    // edit layer의 칠 layer weight를 쓴다. 평면이 없는 component에는 0이 아닌 값을 쓸 때만 평면을
    // 만들고(alpha 평면 없이 — alpha 1·더하기), 쓴 뒤 component 평면이 전부 0이면 평면을 뺀다(UE
    // SetAlphaData의 DeleteLayerIfAllZero). alpha 평면이 있는 weight 평면은 0이어도 섞기 마커로
    // 병합을 바꾸므로 빼지 않는다. 칠 제한·다른 layer 맞춤(5.6절)은 하지 않는다(TN8). 실패:
    // WriteHeights와 같고, null layerInfo도 InvalidArgument다.
    Result<TerrainEditAccess> WriteWeights(const Guid& layerGuid, const AssetId& layerInfo,
                                           const TerrainVertexRect& rect,
                                           Span<const uint8> values) noexcept;

    // component 경계의 겹친 정점을 맞춘다(2.3절). 정점마다 그 정점을 가진 component 가운데
    // sectionBase가 행 우선으로 가장 작은 것의 값이 기준이고, layer 높이·height alpha·edit layer
    // weight와 그 alpha·병합 높이·법선 X·Y·병합 weight를 맞춘다. 없는 height alpha·weight 평면은
    // 0, 없는 weight alpha 평면은 alpha 1·더하기(TerrainAlphaCodec::PackedOpaqueAdditive)로 보고,
    // 기준에 그와 다른 값이 있으면 평면을 만든다. 어긋난 (component, 기준 component, 평면)마다
    // Error 로그 하나(terrainName, 두 sectionBase, 평면, 첫 어긋난 정점, 맞춘 수)를 남긴다. sink는
    // 부르지 않는다. 맞춘 값 수(평면마다 센다)를 돌려준다. 실패: 할당 실패는 OutOfMemory(이미 맞춘
    // 평면은 그대로 둔다 — 다시 부르면 이어서 맞춘다).
    Result<usize> ReconcileSharedVertices(StringView terrainName) noexcept;

    // 모든 component에서 전부 0인 weight 평면(edit layer weight와 병합 weight)을 뺀다(UE
    // DeleteUnusedLayers). alpha 평면이 있는 edit layer weight 평면은 병합을 바꿀 수 있어 남긴다.
    // 병합 결과를 넣은 뒤 부른다. 읽는 값·병합 결과는 바뀌지 않으므로 sink는 부르지 않는다. 뺀
    // 평면 수를 돌려준다.
    usize RemoveUnusedPaintLayers() noexcept;

private:
    TerrainEditData() noexcept = default;

    // 지형 정점 좌표 사각형과 component 하나의 겹침(component 정점 좌표, 양끝 포함)이다.
    struct LocalRect {
        int32 minX = 0;
        int32 minY = 0;
        int32 maxX = 0;
        int32 maxY = 0;
    };

    // 걸친 component를 도는 차례다.
    enum class TouchOrder : uint8 {
        RowMajor,
        ReverseRowMajor,
    };

    Result<void> ValidateRect(const TerrainVertexRect& rect, usize valueCount) const noexcept;
    const TerrainEditLayerState* FindLayerState(const Guid& layerGuid) const noexcept;
    // layerGuid의 데이터를 읽거나 쓸 수 있는지다. 모르는 layer는 InvalidArgument, 데이터를 저장하지
    // 않는 layer는 Unsupported다.
    ErrorCode CheckStoredLayer(const Guid& layerGuid) const noexcept;
    bool Overlap(int32 componentIndex, const TerrainVertexRect& rect,
                 LocalRect& local) const noexcept;
    usize CountSkippedVertices(const TerrainVertexRect& rect) const noexcept;
    // 사각형에 걸친 component마다 visit(component 번호, LocalRect)를 order 차례로 부른다. 할당하지
    // 않는다(정의는 Private/Edit/TerrainEditDataInternal.h).
    template <typename Visit>
    void ForEachTouched(const TerrainVertexRect& rect, TouchOrder order,
                        Visit&& visit) const noexcept;
    // 걸친 component를 큰 sectionBase부터 돌며 select(component 번호)가 준 평면(비면 0)을 out에
    // 복사한다. 그래서 겹친 정점은 가장 작은 sectionBase 값이 남는다. 이 파일 밖에서 쓰지 않는다
    // (정의는 TerrainEditDataRead.cpp).
    template <typename T, typename SelectPlane>
    TerrainEditAccess CopyOut(const TerrainVertexRect& rect, Span<T> out,
                              SelectPlane&& select) const noexcept;
    Result<TerrainEditAccess> WritePlane(const Guid& layerGuid, TerrainChangePlane plane,
                                         const AssetId& layerInfo, const TerrainVertexRect& rect,
                                         Span<const uint16> values16,
                                         Span<const uint8> values8) noexcept;

    int32 componentSizeQuads_ = 0;
    Array<TerrainEditComponent> components_{TerrainAllocator()};
    Array<TerrainEditLayerState> layers_{TerrainAllocator()};
    // 입력 번호의 sectionBase 칸 색인이다(찾기·행 우선 순회).
    TerrainComponentGrid grid_;
    TerrainChangeSink* sink_ = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
