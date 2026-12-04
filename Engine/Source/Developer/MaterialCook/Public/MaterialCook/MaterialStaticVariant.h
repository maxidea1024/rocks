#pragma once

#include <Core/Result.h>
#include <MaterialCook/MaterialStaticVariantInputs.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// MaterialInstance가 static 변형인가다(Docs/Design/MaterialSystem 12.9절 MS6b 2항 — UE
// UMaterialInstance::InitStaticPermutation, MaterialInstance.cpp:2422). 부모가 있고 이 인스턴스의
// 자기 override가 부모 사슬의 유효 값을 바꾸면 참이다:
// - static 값(StaticSwitch·StaticComponentMask·StaticEnum): parameterId마다(번역이 parameterId로
//   찾는다 — 유효 입력 합치기와 같은 기준) 이 인스턴스의 처음 override가 부모 사슬에서 가장 가까운
//   같은 parameterId override와 다르거나, 부모 사슬에 없으면 다르다.
// - 변형을 만드는 trait 11칸(MaterialTraitOverrides::HasStaticPermutationOverrides): 칸마다 부모
//   사슬의 가장 가까운 override, 없으면 루트 Material traits와 비교한다(opacityMaskClipValue는
//   1e-8 근사 — UE IsNearlyEqual). 사용 대상은 이름마다 가장 가까운 추가·제거, 없으면 루트 usage다.
//   루트가 엔진 기본 머티리얼이면 trait 칸은 보지 않는다(UE MI:5172–5176).
// - 레이어 스택 override는 유효 레이어 스택이 부모의 유효 스택과 다르면 참이다(12.10절 MS7a 2항 —
//   ResolveMaterialLayerStack).
// 에셋 Registry 접근 범위 안에서 부른다(부모 사슬은 hard 참조라 함께 상주한다).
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
// 오류: IsMaterialStaticVariant와 같다(부모 없음은 NotFound), 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
ResolveMaterialStaticVariantInputs(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle instance,
                                   MaterialStaticVariantInputs& out) noexcept;

} // namespace rocks
