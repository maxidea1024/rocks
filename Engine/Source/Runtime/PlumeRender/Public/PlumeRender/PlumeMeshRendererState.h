#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <Plume/PlumeMeshEntry.h>
#include <Plume/PlumeUserObjectValue.h>

namespace rocks {

// 장면 표현이 Mesh 렌더러마다 가진 종류별 상태다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5절 — PlumeRendererState::mesh). 렌더러 상태를 다시
// 만들면 새로 생긴다.
// - userIndices·userValues: 메시·머티리얼 User 객체 리더(PlumeRuntimeMeshRenderer::userObjects
//   차례)의 저장소 번호와 tick 직후 읽은 값.
// - resolvedUserIndices·resolvedUserValues: 마지막 풀이에 쓴 번호와 값(바뀌면 다시 푼다).
// - resolved: 한 번 이상 풀었다(풀이가 실패하면 거짓으로 돌아가 다음 tick에 다시 푼다).
// - entries: 마지막 풀이의 그릴 메시 목록(PlumeResolveMeshEntries — 비면 그 렌더러 묶음 없음).
// - entriesUnsent: entries를 다시 푼 뒤 아직 sentEntries로 옮기지 않았다(묶음 보내기가 성공하거나
//   묶음 내용이 같으면 옮긴다).
// - sentEntries: 장면에 받아들여진 이 렌더러 자원 묶음의 목록(묶음 칸 차례 — 원소마다 슬롯 전부
//   머티리얼 칸, LOD마다 메시 칸).
// - priorEntries·hasPrior: 장면이 옛 묶음을 보여 주는 동안 그 옛 묶음의 목록(10.21.5절 앞 목록
//   규칙 — ParticleGroupOf의 showsPrevious면 이것으로 그린다). 상태를 다시 만든 뒤 장면이 다른
//   실행 설정의 옛 묶음을 보여 주는 동안은 빈 목록이다(그 동안 그리지 않는다).
// - materialWarned: 머티리얼이 아닌 섹션 머티리얼 객체를 알렸다(렌더러마다 Warning 한 번 — null
//   머티리얼로 보낸다).
// - leaseWarned: lease를 얻지 못해 알린 메시 에셋(에셋마다 Warning 한 번 — 빈 lease로 보낸다).
//
// 수명: PlumeRendererState가 가진다. 이동만 된다. 스레드: 게임 lane 전용이다.
struct PlumeMeshRendererState {
    explicit PlumeMeshRendererState(Allocator& allocator) noexcept
        : userIndices(allocator), userValues(allocator), resolvedUserIndices(allocator),
          resolvedUserValues(allocator), entries(allocator), sentEntries(allocator),
          priorEntries(allocator), leaseWarned(allocator) {
    }

    Array<int32> userIndices;
    Array<PlumeUserObjectValue> userValues;
    Array<int32> resolvedUserIndices;
    Array<PlumeUserObjectValue> resolvedUserValues;
    bool resolved = false;
    Array<PlumeMeshEntry> entries;
    bool entriesUnsent = false;
    Array<PlumeMeshEntry> sentEntries;
    Array<PlumeMeshEntry> priorEntries;
    bool hasPrior = false;
    Array<AssetId> leaseWarned;
    bool materialWarned = false;
};

} // namespace rocks
