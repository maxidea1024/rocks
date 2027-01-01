#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeRender/PlumeRendererState.h>
#include <PlumeRender/PlumeResourceGroupRange.h>
#include <PlumeRender/PlumeSentMeshKey.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Rendering/ParticleMeshKey.h>

// Mesh 렌더러의 행 자원 묶음 칸 모으기다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5절 — 섹션 머티리얼 칸·메시 LOD 칸).
namespace rocks {

class AssetLease;
class PlumeRenderAssetLookup;

// Mesh 렌더러 상태마다 entries로 묶음 칸을 목록 끝에 더하고 groups의 같은 번호 범위를 채운다
// (groups는 PlumeCollectRendererMaterialResources가 상태마다 하나씩 만든 것 — Mesh 범위는 비어
// 있어야 한다). 칸은 원소 차례로:
// - 섹션 머티리얼: 원소마다 슬롯 전부(entry.materials 크기 — 칸 번호 = 원소의 첫 칸 + slot). 빈
//   handle은 null 머티리얼, 머티리얼 에셋이 아닌 객체는 null과 렌더러마다 Warning 한 번
//   (materialWarned).
// - 메시: 원소마다 LOD [firstLod, firstLod + lodCount)의 키(meshes)와 비교 키(meshKeys — version은
//   lease 객체). lease는 원소마다 AcquireMeshLease로 한 번 잡아 leases에 둔다(meshes의 lease가
//   가리킨다 — leases를 비우기 전까지 유효). OutOfMemory가 아닌 lease 오류는 메시 에셋마다 Warning
//   한 번(leaseWarned) 뒤 빈 lease다.
// leases는 앞 내용을 지운다(다른 목록은 끝에 더한다). system은 경고에 쓰는 시스템 이름이다.
// 오류: OutOfMemory(목록은 중간 상태 — 부르는 쪽이 이번 묶음을 버린다).
Result<void> PlumeCollectMeshResources(const PlumeRenderAssetLookup& lookup, StringView system,
                                       Span<PlumeRendererState> states,
                                       Array<SceneMaterialRef>& materials,
                                       Array<ParticleMeshKey>& meshes,
                                       Array<PlumeSentMeshKey>& meshKeys, Array<AssetLease>& leases,
                                       Array<PlumeResourceGroupRange>& groups) noexcept;

} // namespace rocks
