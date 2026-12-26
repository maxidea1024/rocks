#pragma once

#include <Core/Result.h>
#include <MaterialCook/MaterialStaticVariantInputs.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class CookDependencyOpener;
struct ObjectAccessContext;
class ObjectRegistry;

// MaterialInstance가 static 변형인가다(Docs/Design/MaterialSystem 12.11절 MS7c — UE
// UMaterialInstance::InitStaticPermutation, MaterialInstance.cpp:2422). 부모가 있고 사슬 끝에
// 루트가 있으며 HasMaterialStaticVariantOverrides(자기 static 값·변형 trait·레이어 스택 override)가
// 참이면 참이다. 색인 태그·런타임 경고와 같은 함수라 사용 대상 유도가 변형 아래로 내려가지 않아도
// 셰이더가 빠지지 않는다. UE와 다른 점(trait 값 비교·엔진 특수 머티리얼 예외 없음)은 12.11절. 에셋
// Registry 접근 범위 안에서 부른다(부모 사슬은 hard 참조라 함께 상주한다).
//
// 사용 예(인스턴스 쿠킹 처리기):
//   auto variant = IsMaterialStaticVariant(*context.registry, context.access, asset);
//   if (variant && variant.Value()) { ... }
//
// 오류: instance가 null이면 InvalidArgument, MaterialInstance가 아니면 TypeMismatch, 부모 사슬이
// MaterialInstance·Material이 아닌 객체에 닿으면 TypeMismatch, 사슬에 루트 Material이 없으면
// NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData(Error Log), 객체를 열지 못함.
ROCKS_MATERIALCOOK_API Result<bool> IsMaterialStaticVariant(ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle instance) noexcept;

// instance의 유효 번역 입력을 out에 채운다(out을 비우고 채운다 — 12.9절 MS6b 8항). 변형 판정과
// 무관하게 사슬을 합친다(판정은 IsMaterialStaticVariant). 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예:
//   MaterialStaticVariantInputs inputs(allocator);
//   if (auto resolved = ResolveMaterialStaticVariantInputs(registry, access, instance, inputs)) {
//       translation.staticParameters = inputs.statics.View();
//   }
//
// opener가 있으면 부모마다 그것이 정한 판을 읽는다(FollowMaterialAsset).
//
// 오류: IsMaterialStaticVariant와 같다(부모 없음은 NotFound), 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
ResolveMaterialStaticVariantInputs(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle instance, MaterialStaticVariantInputs& out,
                                   CookDependencyOpener* opener = nullptr) noexcept;

} // namespace rocks
