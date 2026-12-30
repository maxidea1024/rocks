#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <Object/ObjectHandle.h>

// 머티리얼이 실제로 쓰는 텍스처 모으기다(Docs/Design/MeshEditor 8.7.1절 4 — UE
// UMaterialInterface::GetUsedTextures).
namespace rocks {

// material(Material 또는 MaterialInstance)의 셰이더가 읽는 텍스처를 out에 채운다(out을 비우고
// 채운다 — 같은 텍스처는 한 번, 순서는 번역한 텍스처 slot 순). 그래프를 기본 번역 대상(PC·품질
// 없음)으로 번역해 진입점에서 닿는 텍스처만 본다: 출력에 이어지지 않은 노드, static 스위치가
// 고르지 않은 가지, 숨긴 레이어의 텍스처는 빠진다. 인스턴스면 사슬의 static 값·기본 속성·레이어
// 스택으로 번역하고, 텍스처·sparse volume texture 파라미터는 잎에 가장 가까운 null 아닌 override
// 값이다(런타임 ResolveMaterialInstanceParameters와 같은 규칙). 커브 atlas도 텍스처다. 런타임
// 가상 텍스처는 텍스처 에셋이 아니라 빠진다. 저장하지 않은 편집도 반영한다.
//
// 그래프가 쓰는 함수·텍스처 패키지를 opener로 연다. 편집기는 연 패키지를 닫지 않는다(닫으면 공용
// 에셋 실행 취소 기록이 비워진다 — AssetPreSaveHook과 같은 규칙).
//
// 비용은 번역 한 번이다. 프레임마다 부르지 말고 머티리얼이 바뀌거나 메뉴를 펼칠 때 부른다.
//
// 반환: 번역했으면 true, 출력 노드가 없거나 그래프 오류(열지 못한 텍스처를 쓰는 노드 포함)로
// 번역하지 못했으면 false(out은 빈다 — UE도 컴파일하지 못한 머티리얼은 텍스처가 없다).
//
// 인자: context.registry·opener는 필수다. catalog는 registry의 NamePool 위에 만든 카탈로그
// (MaterialCookCatalog)이고, attributes는 프로젝트 custom 속성 표다(없으면 내장 표만).
//
// 사용 예(메시 편집기의 슬롯 텍스처 메뉴):
//   Array<ObjectHandle> textures(allocator);
//   auto used = CollectMaterialUsedTextures(gather, catalog.Catalog(), slotMaterial, textures);
//   if (!used) { /* Warning */ }
//
// 오류: registry·opener·material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면
// TypeMismatch, 부모가 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면
// CorruptData, 모으기·번역의 시스템 오류, 할당 실패.
// 실패하면 out은 빈다. 에디터 데이터 없는 빌드에서는 Unsupported다(그래프가 없다).
// 스레드: Registry 소유 스레드 전용이다.
ROCKS_MATERIALCOOK_API Result<bool>
CollectMaterialUsedTextures(const MaterialCookGatherContext& context,
                            const material::MaterialNodeCatalog& catalog, ObjectHandle material,
                            Array<ObjectHandle>& out,
                            const material::MaterialAttributeTable* attributes = nullptr) noexcept;

} // namespace rocks
