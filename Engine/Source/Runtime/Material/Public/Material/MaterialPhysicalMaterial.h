#pragma once

#include <Core/Result.h>
#include <Material/MaterialRootSubstitute.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼 사슬을 따라가는 최대 단계 수다(인스턴스 사슬 순환은 검증 V3 오류라 로드된 데이터에는
// 없어야 한다 — 넘으면 계약 위반으로 보고 엔진 기본 물리 재질로 둔다, UE 재진입 표지 대응).
inline constexpr usize MaxMaterialPhysicalMaterialChain = 64;

// 머티리얼의 물리 재질이다(Docs/Design/PhysicsModule 7.1.32절 PH7b1a, UE UMaterial·
// UMaterialInstance::GetPhysicalMaterial — Material.cpp:2380, MaterialInstance.cpp:2148–2179).
// material은 Material 또는 MaterialInstance다. Material이면 physicalMaterial, 인스턴스면
// overridePhysicalMaterial이 참일 때 자기 physicalMaterial, 거짓이면 부모를 따른다. 결과가
// null이면 엔진 기본 물리 재질이다(부르는 쪽이 기본 재질 값으로 둔다). 에셋 Registry 접근 범위
// 안에서 부른다(물리 재질·부모는 hard 참조라 머티리얼과 함께 상주한다).
//
// 사슬이 MaxMaterialPhysicalMaterialChain을 넘으면(순환) Warning 뒤 null이다(UE 재진입이면 기본
// Surface 머티리얼의 값 — 엔진 기본 머티리얼은 물리 재질이 없다).
//
// 사용 예(메시 슬롯 머티리얼의 물리 재질 — 메시 로드 범위 안):
//   auto physical = ResolveMaterialPhysicalMaterial(registry, access, slot.material.Handle());
//   if (physical && !physical.Value().IsNull()) { /* ReadPhysicalBodyMaterial(...) */ }
//
// substitute가 있으면 루트를 바꿔 읽는다(MaterialRootSubstitute).
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 객체를 열지 못함(Resolve의 오류 — 회수·접근).
ROCKS_MATERIAL_API Result<ObjectHandle>
ResolveMaterialPhysicalMaterial(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle material,
                                const MaterialRootSubstitute& substitute = {}) noexcept;

} // namespace rocks
