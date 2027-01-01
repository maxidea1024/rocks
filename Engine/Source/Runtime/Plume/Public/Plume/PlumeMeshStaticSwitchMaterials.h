#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// Mesh 렌더러의 static bool 머티리얼 원본을 모으는 함수다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b — 저장 태그 hook과 시스템 쿠킹 처리기가 같이
// 쓴다).
namespace rocks {

class ObjectRegistry;
class PlumeMeshRendererProperties;
struct ObjectAccessContext;

// renderer의 원본 머티리얼을 out에 담는다(UE GetUsedMaterials(nullptr) — NMRP:986–1023·915–958과
// 다르다, PUD470): meshes[].mesh마다 materialSlots 전부의 머티리얼(에디터 메시는 renderData가 비어
// 섹션이 쓰는 슬롯을 모른다 — UE는 섹션이 쓰는 슬롯만), enableMaterialOverrides이고 그 슬롯
// 덮어쓰기에 explicitMaterial이 있으면 그것(User binding은 보지 않는다), null·중복 제외(UE는 null
// 슬롯을 기본 표면 머티리얼로 채운다 — 에셋이 아니라 레시피를 낼 수 없다), 처음 나온 차례다.
// meshParameterBinding (User 메시)은 보지 않고 대체 mesh 필드만 본다 —
// PlumeMeshRendererBindsUserMesh로 따로 묻는다.
//
// 사용 예(저장 hook):
//   Array<ObjectHandle> materials(scratch);
//   if (auto collected = PlumeCollectMeshStaticSwitchMaterials(registry, access, mesh, materials);
//       !collected) { return collected; }
//
// 오류: 메시 handle이 있는데 StaticMesh로 풀리지 않음(그 Resolve 오류 — 메시 패키지가 열려 있어야
// 한다), 할당 실패. 실패하면 out은 빈다.
ROCKS_PLUME_API Result<void>
PlumeCollectMeshStaticSwitchMaterials(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const PlumeMeshRendererProperties& renderer,
                                      Array<ObjectHandle>& out) noexcept;

// renderer의 메시 원소 가운데 User 메시 binding(meshParameterBinding)이 있는 것이 있으면 참이다.
// 그런 메시의 슬롯 머티리얼은 static bool 레시피를 내지 않는다(UE와 같다 — PUD470, PUO61).
ROCKS_PLUME_API bool
PlumeMeshRendererBindsUserMesh(const PlumeMeshRendererProperties& renderer) noexcept;

} // namespace rocks
