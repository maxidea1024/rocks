#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainMergedData.h>
#include <Terrain/Edit/TerrainNeighborEdges.h>
#include <Terrain/Edit/TerrainStoredGrassMap.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 하나의 편집 소스이다(Docs/Design/Terrain 2.3절, TND6). TerrainComponent(TN2)가 소유하는
// 리플렉션 밖 메모리 객체이고, 저장할 때 TerrainEditDataFormat의 byte 형식으로 레벨 패키지의
// component별 bulk에 두며, 열 때 그 bulk에서 읽는다. 쿠킹 게임에는 없다(에디터 데이터 빌드 전용).
//
// 모든 평면은 component 정점 V = (componentSizeQuads + 1)²개를 행 우선(y 바깥, x 안)으로 둔다.
// component 경계 줄은 이웃과 겹치며 겹친 정점은 늘 같은 값이어야 한다(쓰기는 TerrainEditData가
// 맞춘다 — 5.5절).
//
// - layers: edit layer마다 한 칸(아래가 0번 — Terrain::editLayers 순서와 무관하게 layerGuid로
// 찾는다).
// - merged: 병합 결과(5.3절).
// - neighborEdges: 이웃 경계 바깥 한 줄(9.3절).
// - grass: 병합 결과와 머티리얼에서 만든 grass map과 그 생성 키(6.8.2절).
//
// 사용 예:
//   auto created = TerrainComponentEditData::TryCreate(63);   // 64² 정점, 병합 높이 32768
//   auto layer = created.Value().TryAddLayer(standardLayerGuid);
//   layer.Value()->heights[0] = TerrainHeightCodec::FromLocalHeight(100.0f);
//
// 수명: 평면은 Terrain 모듈 할당기(TerrainAllocator)를 쓴다. 이동만 되고 복사는 안 된다. 병행
// 사용은 소유자가 동기화한다.
struct ROCKS_TERRAIN_API TerrainComponentEditData {
    int32 componentSizeQuads = 0;
    Array<TerrainEditLayerData> layers{TerrainAllocator()};
    TerrainMergedData merged;
    TerrainNeighborEdges neighborEdges;
    TerrainStoredGrassMap grass;

    // 정점 수 V = (componentSizeQuads + 1)²다.
    usize VertexCount() const noexcept;

    // 빈 편집 소스를 만든다: edit layer 없음, 병합 높이는 모두 32768(로컬 0), 법선 byte는
    // 127·127(UE 기본 texel), 칠 layer 없음, 이웃 없음. 실패: 허용 밖 component 크기(TerrainSizing
    // IsValidComponentSizeQuads)는 InvalidArgument, 할당 실패는 OutOfMemory.
    static Result<TerrainComponentEditData> TryCreate(int32 componentSizeQuads) noexcept;

    // 모든 값의 사본이다(병합 결과, 이웃 줄, grass map도 함께 — grass map은 같은 객체를 함께 쥔다).
    // component를 다른 region으로 옮길 때 쓴다 (Docs/Design/Terrain 9.8.3절). 할당 실패는
    // OutOfMemory다.
    //
    // 사용 예:
    //   auto copy = component.EditData()->TryClone();
    Result<TerrainComponentEditData> TryClone() const noexcept;

    // edit layer 데이터를 더한다: 높이는 모두 32768(변화 없음), height alpha·칠 layer 없음. 칠
    // layer는 돌려받은 layer의 TryAddWeights(layerInfo, VertexCount())로 더한다. 실패: null GUID나
    // 허용 밖 componentSizeQuads(기본 생성 객체 포함)는 InvalidArgument, 이미 있으면 AlreadyExists,
    // 할당 실패는 OutOfMemory. 포인터는 layers를 바꾸기 전까지 유효하다.
    Result<TerrainEditLayerData*> TryAddLayer(const Guid& layerGuid) noexcept;

    // layerGuid의 edit layer 데이터를 찾는다. 없으면 nullptr다. 포인터는 layers를 바꾸기 전까지
    // 유효하다.
    TerrainEditLayerData* FindLayer(const Guid& layerGuid) noexcept;
    const TerrainEditLayerData* FindLayer(const Guid& layerGuid) const noexcept;

    // layerGuid의 edit layer 데이터 자리(layers 번호)다. 없으면 NotFound다.
    Result<usize> FindLayerIndex(const Guid& layerGuid) const noexcept;

    // layerGuid의 edit layer 데이터를 빼서 돌려준다(Docs/Design/Terrain 5.5절 TN2d2 — edit layer
    // Delete·Collapse, layer 항목 기록의 되돌림). 뒤 항목은 한 칸씩 당긴다. 실패: 없으면 NotFound
    // (아무것도 바꾸지 않는다). 예:
    //   auto removed = data.TryRemoveLayer(layerGuid);
    Result<TerrainEditLayerData> TryRemoveLayer(const Guid& layerGuid) noexcept;

    // layer를 position 자리에 넣는다(Docs/Design/Terrain 5.5절 TN2d2 — 뺀 항목을 같은 자리로
    // 되돌리기). position이 layers 수보다 크면 끝에 넣지 않고 InvalidArgument다. 실패: null GUID·
    // 평면 길이가 이 component의 정점 수와 다름(선택 평면은 0 또는 V)·weight 항목 규칙 위반은
    // InvalidArgument, 같은 GUID가 있으면 AlreadyExists, 할당 실패는 OutOfMemory(모두 아무것도
    // 바꾸지 않는다). 포인터는 layers를 바꾸기 전까지 유효하다. 예:
    //   auto restored = data.TryInsertLayer(position, Move(removed.Value()));
    Result<TerrainEditLayerData*> TryInsertLayer(usize position,
                                                 TerrainEditLayerData&& layer) noexcept;

    // 구조 규칙을 검사한다: 허용 component 크기, 모든 평면 길이 V(선택 평면은 0 또는 V), null이
    // 아니고 겹치지 않는 layerGuid, layer 안·병합 결과 안에서 null이 아니고 겹치지 않는 layerInfo
    // (다른 layer끼리는 같아도 된다), 이웃 방향마다 0 또는 변 CSQ + 1·모서리 1, 있으면 같은 크기의
    // grass map. 어기면 InvalidArgument, 겹침 검사용 정렬 사본의 할당 실패는 OutOfMemory다. 비용은
    // 항목 수 n에 대해 n log n이다.
    Result<void> Validate() const noexcept;
};

} // namespace rocks

#else // ROCKS_WITH_EDITOR_DATA

namespace rocks {

// 에디터 데이터가 없는 빌드의 빈 정의다. TerrainComponent의 소유 자리(ROCKS_NATIVE UniquePtr —
// 리플렉션 선언은 조건 블록에 둘 수 없다, RMC2501)가 모든 빌드에 있고 UniquePtr 소멸이 완전 타입을
// 요구하므로 이름과 정의만 둔다. 넣는 API(SetEditData)가 없어 이 빌드에서 자리는 늘 null이다.
struct TerrainComponentEditData {};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
