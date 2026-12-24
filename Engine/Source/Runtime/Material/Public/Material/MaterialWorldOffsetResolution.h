#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼의 최대 WPO 변위(cm)를 인스턴스 사슬로 푼다(Docs/Design/Renderer 53.5절 FU5, UE
// UMaterialInstance::GetMaxWorldPositionOffsetDisplacement). material은 Material 또는
// MaterialInstance다. 잎에 가장 가까운 override를 쓰고, 없으면 루트 traits 값이다. 0 이하는 제한
// 없음이라 0으로 낸다.
//
// 에셋 Registry 접근 범위 안에서 부른다(부모는 hard 참조라 함께 상주한다).
//
// 사용 예(렌더 머티리얼 기술을 만드는 쪽):
//   auto limit = ResolveMaterialMaxWorldPositionOffset(registry, access, material);
//   desc.maxWorldPositionOffset = limit ? limit.Value() : 0.0f;
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모
// 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘거나 값이 유한하지 않으면
// CorruptData, 객체를 열지 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<float>
ResolveMaterialMaxWorldPositionOffset(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle material) noexcept;

} // namespace rocks
