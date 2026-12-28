#pragma once

#include <Collision/MaterialMaskColor.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼이 쓰는 물리 재질 마스크와 색마다의 물리 재질이다(Docs/Design/PhysicsModule 14.7절).
struct MaterialPhysicalMask {
    // PhysicalMaterialMask다. null이면 마스크를 쓰지 않는다.
    ObjectHandle mask;
    // 색 번호(MaterialMaskColor) 자리의 PhysicalMaterial이다. null이면 그 색은 표면의 물리 재질을
    // 쓴다. mask가 null이면 모두 null이다.
    ObjectHandle materials[MaterialMaskColorCount];
};

// 머티리얼의 물리 재질 마스크다(UE GetPhysicalMaterialMask·GetPhysicalMaterialFromMap). material은
// Material 또는 MaterialInstance다. UE처럼 받은 머티리얼 하나만 본다. 인스턴스의 칸이 비어도 부모의
// 값을 쓰지 않는다. 마스크가 있어도 여덟 재질이 모두 비면 마스크가 없는 것과 같다.
//
// 결과의 객체는 hard 참조라 머티리얼과 함께 상주한다. 에셋 Registry의 접근 범위 안에서 부른다.
//
// 사용 예(메시 로드 범위 안):
//   auto mask = ResolveMaterialPhysicalMask(registry, access, slot.material.Handle());
//   if (mask && !mask.Value().mask.IsNull()) { /* PhysicalMaterialMask::MakeMaskData */ }
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 객체를 열지 못함(Resolve의 오류 — 회수·접근).
ROCKS_MATERIAL_API Result<MaterialPhysicalMask>
ResolveMaterialPhysicalMask(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle material) noexcept;

} // namespace rocks
