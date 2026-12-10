#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 렌더 머티리얼의 텍스처 표를 parameter 단위로 만든다(Docs/Design/Renderer 23.7절 RS0b4b, UE
// FMaterialRenderProxy::GetTextureValue(ParameterInfo)). baseTextures는 artifact 주인의 텍스처 번호
// 공간(ResolveMaterialReferenceTables — 루트 referencedTextures ++ 사슬의 layerTextures,
// MaterialSystem 12.10절 MS7a 5항), parameters·parameterTextures는
// ResolveMaterialInstanceParameters의 출력이다.
// - table = baseTextures 순 handle, 그 뒤 override 텍스처를 하나씩 덧붙인다.
// - override된 Texture parameter(parameterTextures[i]가 루트 기본 텍스처와 다름)는
//   parameters[i].texture를 덧붙인 번호로 고친다. 다른 parameter·상수 샘플은 루트 번호
//   그대로다(쿠킹이 같은 텍스처를 한 자리로 합치므로 루트 자리를 바꾸면 그들까지 바뀐다).
// - override 텍스처의 종류(2D·Cube·2D 배열·Cube 배열·Volume)가 루트 기본 텍스처와 다르면 그
//   parameter만 루트 텍스처로 두고 Error 로그를 남긴다(UE ValidateTextureOverrides).
// 오류: 텍스처 객체를 열지 못함(Resolve의 오류), 할당 실패. 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예:
//   auto resolved =
//       ResolveMaterialInstanceParameters(registry, access, material, parameters, textures);
//   Array<ObjectHandle> table(allocator);
//   MaterialReferenceTables owner(allocator);
//   ResolveMaterialReferenceTables(registry, access, resolved.Value().artifactOwner, owner);
//   BuildMaterialTextureTable(registry, access, owner.textures.View(), textures.View(), parameters,
//                             table);
ROCKS_WORLDINTEGRATION_API Result<void> BuildMaterialTextureTable(
    ObjectRegistry& registry, const ObjectAccessContext& access,
    Span<const ObjectHandle> baseTextures, Span<const ObjectHandle> parameterTextures,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& table) noexcept;

} // namespace rocks
