#pragma once

#include <Core/Result.h>
#include <Material/MaterialRootSubstitute.h>
#include <Material/MaterialLightBakeSettings.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 굽기 설정 값의 범위다(UE MaterialInstance.cpp:4948의 해상도 배율 제한).
inline constexpr float MinLightBakeExportResolutionScale = 0.1f;
inline constexpr float MaxLightBakeExportResolutionScale = 10.0f;

// 머티리얼의 유효 조명 굽기 설정이다(Docs/Design/MaterialSystem 4.6.1절, UE
// UMaterialInstance::GetCastShadowAsMasked·GetEmissiveBoost·GetDiffuseBoost·
// GetExportResolutionScale). material이 Material이면 그 lightBakeSettings다. 인스턴스면 필드마다
// 자기부터 부모 쪽으로 처음 값이 있는 lightBakeOverrides이고, 없으면 루트 Material의 값이다.
// 인스턴스의 lightBakeSettings 필드는 읽지 않는다. 에셋 Registry 접근 범위 안에서 부른다.
//
// 결과는 굽기가 바로 쓸 수 있는 범위다: exportResolutionScale은
// [MinLightBakeExportResolutionScale, MaxLightBakeExportResolutionScale](NaN은 최솟값), boost 둘은
// 0 이상(NaN은 0 — 음의 빛을 만들지 않는다)이다.
//
// 사용 예(정적 조명 굽기 추출):
//   auto settings = ResolveMaterialLightBakeSettings(registry, access, slotMaterial);
//   if (settings && settings.Value().castShadowAsMasked) { /* alpha test 그림자 */ }
//
// substitute가 있으면 루트를 바꿔 읽는다(MaterialRootSubstitute).
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 부모가 없으면 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData(Error Log), 객체를
// 열지 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<MaterialLightBakeSettings>
ResolveMaterialLightBakeSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle material,
                                 const MaterialRootSubstitute& substitute = {}) noexcept;

} // namespace rocks
