#pragma once

#include <Core/Result.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookSources.h>

// 참조 동기화다(Docs/Design/MaterialSystem 12.8절 MS3c "참조 동기화" — UE
// FMaterialCachedExpressionData::ReferencedTextures). Material의 Hard 필드
// referencedTextures(그래프와 함수·레이어 닫힘의 텍스처·커브 atlas)와 parameterCollections(컬렉션
// 노드)를 그래프에서 다시 채운다. 쿠킹은 같은 모으기 결과가 필드 안에 드는지 대조한다(빠졌으면
// "다시 저장" — 쿠킹 대상 확장과 cookKey가 이 Hard 간선에 기댄다).
//
// 사용 예(저장 명령·에디터 컴파일):
//   bool changed = false;
//   if (auto synced = SyncMaterialReferences(gather, materialHandle, changed); !synced) { ... }
//   if (changed) { packages.MarkDirty(id); }
namespace rocks {

struct MaterialReferenceTables;

// material의 두 필드를 모은 참조((역할, AssetId) 순 — 텍스처 다음 atlas, 중복 없음 — 열지 못한
// 참조는 뺀다)로 바꾼다. changed는 필드가 바뀌었는가다. 오류: material이 Material이 아니면
// TypeMismatch, 모으기 오류, Registry 참조 변경 오류, 할당 실패. 에디터 데이터 없는 빌드에서는
// Unsupported다(그래프가 없다).
ROCKS_MATERIALCOOK_API Result<void> SyncMaterialReferences(const MaterialCookGatherContext& context,
                                                           ObjectHandle material,
                                                           bool& changed) noexcept;

// sources에서 모은 참조의 번호 공간이다(SyncMaterialReferences가 필드에 쓸 값과 같다 — 표마다 out을
// 비우고 채운다). 아직 저장하지 않아 필드가 그래프보다 뒤처진 머티리얼을 메모리에서 번역할 때
// ResolveMaterialReferenceTables 대신 쓴다(Docs/Design/MaterialEditor 12.5b절). 오류: 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
CollectMaterialReferenceTables(const MaterialCookSources& sources,
                               MaterialReferenceTables& out) noexcept;

// sources(같은 material 그래프에서 모은 결과)의 텍스처·atlas·컬렉션 참조가 material 필드 안에
// 모두 있는가다. 빠진 첫 참조의 AssetId를 missing에 쓴다. 오류: Registry 조회 오류.
ROCKS_MATERIALCOOK_API Result<bool>
MaterialReferencesInSync(const MaterialCookGatherContext& context, ObjectHandle material,
                         const MaterialCookSources& sources, AssetId& missing) noexcept;

// 인스턴스 레이어 참조 동기화다(12.10절 MS7a 5항). overridesLayerStack인 instance의 layerTextures·
// layerCollections를 유효 레이어 스택(ResolveMaterialLayerStack)으로 루트 그래프를 모은 참조 가운데
// 루트 표와 조상 레이어 표에 없는 것으로 바꾸고, 아니면 비운다. 인스턴스를 만들거나 고치는
// 쪽(Unreal 교환 인스턴스 임포트·에디터 저장)이 부른다. changed는 필드가 바뀌었는가다. 오류:
// instance가 MaterialInstance가 아니면 TypeMismatch, 부모 없음 NotFound, 유효 스택·모으기 오류,
// Registry 참조 변경 오류, 할당 실패. 에디터 데이터 없는 빌드에서는 Unsupported다.
//
// 사용 예:
//   bool changed = false;
//   if (auto synced = SyncMaterialInstanceReferences(gather, instance, changed); !synced) { ... }
ROCKS_MATERIALCOOK_API Result<void>
SyncMaterialInstanceReferences(const MaterialCookGatherContext& context, ObjectHandle instance,
                               bool& changed) noexcept;

// sources(instance 변형의 모으기 결과)의 텍스처·atlas·컬렉션 참조가 instance 번호 공간(루트 표 ++
// 사슬 레이어 표 — ResolveMaterialReferenceTables)에 모두 있는가다. 빠진 첫 참조의 AssetId를
// missing에 쓴다. 오류: 번호 공간 조회 오류.
ROCKS_MATERIALCOOK_API Result<bool>
MaterialInstanceReferencesInSync(const MaterialCookGatherContext& context, ObjectHandle instance,
                                 const MaterialCookSources& sources, AssetId& missing) noexcept;

} // namespace rocks
