#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/Edit/TerrainRecordDirection.h>
#include <TerrainTools/Edit/TerrainWeightPlaneRecord.h>

namespace rocks {

// 사각형 기록 하나를 component 편집 원천과 맞바꾼다(Docs/Design/Terrain 5.7절 TN2d4 — 에디터
// 기록 단계의 undo·redo). where의 layerGuid·plane·layerInfo·planeIndex·localRect가 자리이고(값
// span·planeExisted는 보지 않는다), held16(Heights·HeightAlpha) 또는 held8(Weights)이 쥔 값(행
// 우선, 사각형 크기), heldPlaneExists가 쥔 쪽 평면 있음 표지다. 맞바꾼 뒤 held에는 바꾸기 전
// 편집 원천 값이, heldPlaneExists에는 바꾸기 전 평면 있음이 들어간다. 같은 기록을 두 번 부르면
// 처음 상태로 돌아온다.
//
// 평면 규칙: 쥔 쪽에 평면이 있고 지금 없으면 0으로 만든 뒤 바꾸고(Weights는 planeIndex 자리 —
// 쓰기가 만든 평면의 첫 값과 같다), 쥔 쪽에 없고 지금 있으면 바꾼 뒤 평면을 빼며, 둘 다 없으면
// 아무것도 하지 않는다. Heights 평면은 늘 있다.
//
// 실패(아무것도 바꾸지 않는다): layer 항목이 없으면 NotFound, 사각형이 component 밖이거나
// 뒤집혔거나 쥔 값 길이가 사각형과 다르거나 평면 길이가 component 정점 수와 다르거나 Weights의
// layerInfo가 null이거나 planeIndex가 목록 길이를 넘으면 InvalidArgument, 뺄 평면이 맞바꾼 뒤 모두
// 0이 아니거나 alpha 평면이 있으면 CorruptData(기록이 순서를 벗어났거나 원천이 바뀌었다 — 빼면 값이
// 조용히 사라진다), 평면 만들기 할당 실패 OutOfMemory.
//
// 사용 예:
//   bool exists = record.planeExisted;
//   auto swapped = TerrainSwapChangeRect(data, record, held16.View(), held8.View(), exists);
ROCKS_TERRAINTOOLS_API Result<void> TerrainSwapChangeRect(TerrainComponentEditData& data,
                                                          const TerrainChangeRecord& where,
                                                          Span<uint16> held16, Span<uint8> held8,
                                                          bool& heldPlaneExists) noexcept;

// layer 항목 기록 하나를 direction으로 적용한다(5.5절 TN2d2 멱등 규칙 — 5.7절 TN2d4). Undo는
// Added 항목을 빼고 Removed 항목을 entry.position에 넣으며, Redo는 거꾸로다. 넣는 내용은
// Removed면 entry.removed, Added면 entry.added(null이면 중립 항목 — 높이 32768·평면 없음)의
// 사본이다. 이미 그 쪽이면(넣을 항목이 있거나 뺄 항목이 없으면) 아무것도 하지 않는다.
// entry.component는 보지 않는다.
//
// 실패(아무것도 바꾸지 않는다): Removed인데 entry.removed가 null이거나 넣는 자리·내용이 component와
// 맞지 않으면 InvalidArgument, 할당 실패 OutOfMemory.
//
// 사용 예:
//   auto applied = TerrainApplyLayerEntry(data, entry, TerrainRecordDirection::Undo);
ROCKS_TERRAINTOOLS_API Result<void>
TerrainApplyLayerEntry(TerrainComponentEditData& data, const TerrainLayerEntryRecord& entry,
                       TerrainRecordDirection direction) noexcept;

// weight 평면 기록 하나를 direction으로 적용한다(8.10.4절). Undo는 replacement의 평면을 layerInfo로
// 되돌리거나 뺀 평면을 record.planeIndex에 다시 넣고, Redo는 거꾸로다. 이미 그 쪽이면 아무것도 하지
// 않는다. record.component는 보지 않는다.
//
// 실패(아무것도 바꾸지 않는다): layer 항목이 없으면 NotFound, layerInfo가 null이거나 replacement와
// 같거나, 뺀 기록인데 record.removed가 없거나 그 내용이 component와 맞지 않으면 InvalidArgument, 두
// layer info의 평면이 함께 있거나 둘 다 없으면 CorruptData(기록이 순서를 벗어났거나 편집 소스가
// 바뀌었다), 할당 실패 OutOfMemory.
//
// 사용 예:
//   auto applied = TerrainApplyWeightPlane(data, record, TerrainRecordDirection::Undo);
ROCKS_TERRAINTOOLS_API Result<void>
TerrainApplyWeightPlane(TerrainComponentEditData& data, const TerrainWeightPlaneRecord& record,
                        TerrainRecordDirection direction) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
