#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <PlumeTools/PlumeMeshFlipbookLookup.h>
#include <PlumeTools/PlumeMeshFlipbookResult.h>

namespace rocks {

// Mesh 렌더러의 메시 목록을 flipbook 설정으로 다시 만든다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.3절 — UE UNiagaraMeshRendererProperties::RebuildMeshList).
// firstFlipbookFrame의 이름 끝 번호(flipbookSuffixFormat의 {frame_number} 자리)에서 시작해
// numFlipbookFrames개 원소를 둔다. 나머지 프레임 경로는 번호를 flipbookSuffixNumDigits 자리까지
// 0으로 채워 접미 꼴의 모든 {frame_number}에 넣어 만들고 lookup.Find로 찾는다. 렌더러는 안에서
// 쓰기로 빌린다.
//
// 사용 예(편집기 — 트랜잭션 안에서):
//   auto rebuilt = PlumeRebuildMeshList(registry, access, renderer, lookup);
//   if (rebuilt && rebuilt.Value().missingFrames > 0) { /* 메시지 로그 */ }
//
// 결과: 꺼짐 Disabled(목록 그대로), 접미 꼴에 토큰 없음 MissingFrameNumber(첫 원소만, Warning
// 로그), 그 밖 Rebuilt(없는 프레임은 Warning 로그 하나씩과 메시 없는 원소). 오류: 마지막 프레임
// 번호가 int32를 넘음 InvalidArgument(Error 로그, 목록 그대로), 렌더러가 Mesh 렌더러가 아니거나
// 쓸 수 없음은 Registry 오류, lookup 오류, 할당 실패. 목록을 비운 뒤 실패하면 그때까지 더한 원소가
// 남는다(편집기는 트랜잭션으로 되돌린다). 편집 데이터 없는 빌드는 Unsupported다.
// 수명: lookup은 호출 동안 산다. 스레드: Registry 소유 스레드.
ROCKS_PLUMETOOLS_API Result<PlumeMeshFlipbookResult>
PlumeRebuildMeshList(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle renderer, PlumeMeshFlipbookLookup& lookup) noexcept;

// field를 바꾸면 메시 목록을 다시 만들어야 하는가다(10.17.3절 — enableMeshFlipbook·
// firstFlipbookFrame·flipbookSuffixFormat·flipbookSuffixNumDigits·numFlipbookFrames와 원소 필드
// mesh). 편집기가 속성 변경 뒤 묻는다(flipbook이 켜져 있을 때만 다시 만든다).
//
// 사용 예:
//   if (renderer.enableMeshFlipbook && PlumeMeshListRebuildField(changed)) { /* 다시 만들기 */ }
ROCKS_PLUMETOOLS_API bool PlumeMeshListRebuildField(StringView field) noexcept;

// 원소 lodRange 편집 값을 묶는다(10.17.3절 — UE PostEditChangeProperty 차례): 먼저
// x ∈ [0, StaticMeshMaxLods − 1]·y ∈ [1, StaticMeshMaxLods], 그다음 x ∈ [0, y − 1]·
// y ∈ [x + 1, StaticMeshMaxLods].
//
// 사용 예:
//   entry.lodRange = PlumeClampMeshLodRange(entry.lodRange);
ROCKS_PLUMETOOLS_API IntVec2 PlumeClampMeshLodRange(IntVec2 range) noexcept;

} // namespace rocks
