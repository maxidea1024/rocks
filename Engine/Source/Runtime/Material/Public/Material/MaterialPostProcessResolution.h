#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Material/MaterialRootSubstitute.h>
#include <Material/UserSceneTextureOverride.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼의 후처리 속성을 인스턴스 사슬로 푼다(Docs/Design/Renderer 51.9.7절 PP6d, UE
// UMaterialInstance::GetBlendableLocation·GetBlendablePriority·GetUserSceneTextureOverride).
// material은 Material 또는 MaterialInstance다. 루트가 PostProcess 영역이면 참, 아니면 거짓이다(그때
// traits는 기본값, overrides는 빈다).
//
// - traits: 루트 traits.postProcess에 자리와 priority override를 적용한 값이다. 잎에 가장 가까운
//   override를 쓴다. ReplacingTonemapper는 override로 벗어나거나 들어갈 수 없다(그런 override는
//   건너뛴다). userSceneTexture는 바꾼 이름이고, ReplacingTonemapper면 늘 None이다.
// - overrides: 사용자 장면 텍스처 이름 바꾸기다. key마다 잎에 가장 가까운, value가 None이 아닌
//   항목 하나다. 바꾼 이름을 다시 바꾸지 않는다. 읽는 이름만 있다(쓰는 이름의 override는 key가
//   None이고 traits에 적용한다).
//
// 에셋 Registry 접근 범위 안에서 부른다(부모는 hard 참조라 함께 상주한다).
//
// 사용 예(렌더 머티리얼 기술을 만드는 쪽):
//   material::MaterialPostProcessTraits traits;
//   Array<UserSceneTextureOverride> names(allocator);
//   auto post = ResolveMaterialPostProcess(registry, access, material, traits, names);
//   desc.postProcess = post && post.Value() ? &traits : nullptr;
//
// substitute가 있으면 루트를 바꿔 읽는다(MaterialRootSubstitute).
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모
// 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData, 객체를 열지 못함
// (Resolve의 오류), 할당 실패. 실패하면 traits·overrides의 내용은 정해지지 않는다.
ROCKS_MATERIAL_API Result<bool>
ResolveMaterialPostProcess(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle material, material::MaterialPostProcessTraits& traits,
                           Array<UserSceneTextureOverride>& overrides,
                           const MaterialRootSubstitute& substitute = {}) noexcept;

} // namespace rocks
