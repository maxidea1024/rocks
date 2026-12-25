#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <RenderData/MaterialEnums.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼 표면이 막는 방식이다(blend mode와 양면 — 기하만 보는 빌드가 쓴다).
struct MaterialSurfaceSides {
    BlendMode blendMode = BlendMode::Opaque;
    bool twoSided = false;
};

// 머티리얼의 유효 blend mode와 양면 여부를 인스턴스 사슬로 푼다(Docs/Design/Renderer 37.5a절, UE
// UMaterialInterface::GetBlendMode·IsTwoSided). material은 Material 또는 MaterialInstance다. 값마다
// 잎에 가장 가까운 override를 쓰고, 없으면 루트 traits 값이다.
//
// 에셋 Registry 접근 범위 안에서 부른다(부모는 hard 참조라 함께 상주한다).
//
// 사용 예(거리장 빌드):
//   auto sides = ResolveMaterialSurfaceSides(registry, access, material);
//   if (!sides) { return Result<void>::Failure(sides.Error()); }
//   section.twoSided = sides.Value().twoSided;
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모
// 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData, 객체를 열지
// 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<MaterialSurfaceSides>
ResolveMaterialSurfaceSides(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle material) noexcept;

} // namespace rocks
