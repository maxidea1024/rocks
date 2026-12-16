#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainChangePlane.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

// TerrainEditData 쓰기가 component 하나를 바꾸기 전에 sink에 넘기는 기록이다(Docs/Design/Terrain
// 5.5절 TN1e 세부·5.7절). 에디터 sink는 이것으로 사각형 차이 단계를 만든다.
//
// - componentIndex: TerrainEditData::Create에 넘긴 component 입력 번호.
// - component: 그 입력의 TerrainComponent handle(TerrainEditComponent::handle — World 없는 묶음은
//   null, 5.7절 TN2d4).
// - layerGuid·plane·layerInfo: 바뀌는 평면(layerInfo는 Weights만 — 나머지는 null).
// - localRect: component 정점 좌표(0 – componentSizeQuads)의 사각형, 양끝 포함.
// - before16·before8: 쓰기 전 값(행 우선). Heights·HeightAlpha는 before16, Weights는 before8만
//   채운다. 평면이 없던 자리는 0이다.
// - planeExisted: 쓰기 전에 평면이 있었는가(HeightAlpha·Weights — 쓰기가 평면을 만들거나 뺀다).
// - planeIndex: Weights만 — 쓰기 전 그 평면의 weights 목록 자리(없었으면 쓰기가 붙일 자리 = 목록
//   길이). 모두 0이 되어 빠진 평면을 되살릴 때 같은 자리에 넣는다(5.7절 TN2d4). 나머지는 0이다.
//
// 수명: 값 span은 RecordChange 호출 동안만 유효하다. 남기려면 sink가 복사한다.
struct TerrainChangeRecord {
    int32 componentIndex = 0;
    ObjectHandle component{};
    Guid layerGuid;
    TerrainChangePlane plane = TerrainChangePlane::Heights;
    AssetId layerInfo;
    TerrainVertexRect localRect;
    Span<const uint16> before16;
    Span<const uint8> before8;
    bool planeExisted = true;
    usize planeIndex = 0;
};

} // namespace rocks
