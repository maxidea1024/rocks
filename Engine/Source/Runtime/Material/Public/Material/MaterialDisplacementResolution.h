#pragma once

#include <Core/Result.h>
#include <MaterialSchema/MaterialDisplacementTraits.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼의 변위 값을 인스턴스 사슬로 푼다(Docs/Design/Polyte 9.2절, UE
// UMaterialInstance::GetDisplacementScaling과 GetDisplacementFadeRange). material은 Material 또는
// MaterialInstance다. 칸마다 잎에 가장 가까운 override를 쓰고, 없으면 루트 traits 값이다.
//
// enableTessellation은 셰이더를 고르는 값이라 렌더러는 이것 대신 쿠킹한 셰이더 특성
// (MaterialShaderTraits::usesDisplacement)을 본다.
//
// 에셋 Registry 접근 범위 안에서 부른다(부모는 hard 참조라 함께 상주한다).
//
// 사용 예(렌더 머티리얼 기술을 만드는 쪽):
//   auto displacement = ResolveMaterialDisplacement(registry, access, material);
//   if (displacement) { desc.displacement.magnitude = displacement.Value().magnitude; }
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모
// 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘거나 값이 유한하지 않거나 fade
// 픽셀 수가 음수면 CorruptData, 객체를 열지 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<material::MaterialDisplacementTraits>
ResolveMaterialDisplacement(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle material) noexcept;

} // namespace rocks
