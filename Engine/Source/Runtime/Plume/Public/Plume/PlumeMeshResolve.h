#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumeMeshEntry.h>
#include <Plume/PlumeMeshResolveInput.h>

namespace rocks {

// 설정 메시 원소를 그릴 메시 목록으로 푼다(UE ResolveRenderableMeshInternal·
// FNiagaraRenderableStaticMesh·ApplyMaterialOverrides·Initialize — Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.6절). out을 비우고 원소 차례로 채운다. 원소마다 User 메시가
// Found면 그것, 아니면 explicit 메시가 Found면 그것, 아니면 빠진다(빈 handle이 아닌데 찾지 못하면
// 메시마다 Warning 한 번). LOD 범위는 lodMode 표(PUD237 — useLodRange 끝은 min), 섹션 머티리얼은
// 슬롯 사본에 덮어쓰기(User가 먼저 — 머티리얼이 아니면 Warning 뒤 explicit)를 적용한다. 메시가
// 하나도 풀리지 않으면 out이 빈다(부르는 쪽은 그 인스턴스의 렌더러를 만들지 않는다 — UE
// HasValidMeshes).
//
// 사용 예:
//   Array<PlumeMeshEntry> entries(allocator);
//   if (auto resolved = PlumeResolveMeshEntries(input, entries); !resolved) { return resolved; }
//
// 오류: OutOfMemory, lookup Find 오류. 오류면 out은 빈 상태다. 스레드: 게임 스레드에서만 부른다.
ROCKS_PLUME_API Result<void> PlumeResolveMeshEntries(const PlumeMeshResolveInput& input,
                                                     Array<PlumeMeshEntry>& out) noexcept;

} // namespace rocks
