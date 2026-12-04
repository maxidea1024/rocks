#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// artifact 주인(Material 또는 static 변형 MaterialInstance)의 텍스처·컬렉션 번호 공간을 푼다
// (Docs/Design/MaterialSystem 12.10절 MS7a 5항): 루트 Material의 referencedTextures·
// parameterCollections 뒤에 사슬(루트 쪽 → 주인)의 MaterialInstance::layerTextures·
// layerCollections를 차례로 이은 표다. artifact의 텍스처·컬렉션 번호와 파라미터 표의 기본 텍스처
// 번호가 이 표를 본다. 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예(렌더 — ResolveMaterialInstanceParameters의 artifactOwner로):
//   Array<ObjectHandle> textures(allocator);
//   Array<ObjectHandle> collections(allocator);
//   if (auto tables = ResolveMaterialReferenceTables(registry, access, owner, textures,
//                                                    collections);
//       !tables) { /* 기본 머티리얼 */ }
//
// 오류: owner가 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모가
// 없으면 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData(Error Log), 할당 실패.
// 실패하면 out 내용은 정해지지 않는다.
ROCKS_MATERIAL_API Result<void>
ResolveMaterialReferenceTables(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle owner, Array<ObjectHandle>& textures,
                               Array<ObjectHandle>& collections) noexcept;

} // namespace rocks
