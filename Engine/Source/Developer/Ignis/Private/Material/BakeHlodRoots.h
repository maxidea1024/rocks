#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

class IrModule;
struct MaterialTraitsDesc;

} // namespace rocks::material

// HLOD 용도가 읽는 진입점 결과다(Docs/Design/Ignis 14.9.12절 "뿌리"·"노멀").
namespace rocks::bake_material {

// 노멀 값이 놓인 공간이다.
enum class BakeHlodNormalSpace : uint8 {
    // 정점 접선 기저의 값이다. 같은 메시를 쓰는 인스턴스가 나눠 쓸 수 있다.
    Tangent = 0,
    World = 1
};

// 없는 결과는 NoIrValue이고, BakeHlodSurfaceReader가 셰이더의 기본값을 쓴다.
struct BakeHlodRoots {
    static constexpr uint32 Count = 9;

    material::IrValueId baseColor = material::NoIrValue;
    material::IrValueId emissive = material::NoIrValue;
    material::IrValueId metallic = material::NoIrValue;
    material::IrValueId specular = material::NoIrValue;
    material::IrValueId roughness = material::NoIrValue;
    material::IrValueId ambientOcclusion = material::NoIrValue;
    // Masked 머티리얼에만 있다.
    material::IrValueId opacityMask = material::NoIrValue;
    material::IrValueId shadingModel = material::NoIrValue;
    // 접선 공간이면 TransformTangentNormalToWorld의 인자다. 정점 법선을 그대로 쓰면 없다.
    material::IrValueId normal = material::NoIrValue;
    BakeHlodNormalSpace normalSpace = BakeHlodNormalSpace::Tangent;

    // 있는 결과를 out에 차례로 적고 그 수를 돌려준다. 평가기 Prepare의 roots다.
    uint32 List(material::IrValueId (&out)[Count]) const noexcept;
};

// HLOD 대상으로 번역한 module에서 결과를 찾는다. traits는 그 번역의 유효 traits다.
//
// 사용 예:
//   auto roots = FindBakeHlodRoots(translation.module, traits);
//   if (!roots) { /* 모듈의 계약 위반 */ }
//   material::IrValueId list[BakeHlodRoots::Count];
//   const uint32 count = roots.Value().List(list);
// 오류: 결과의 번호가 범위 밖이거나 형이 다름(InvalidArgument).
ROCKS_IGNIS_API Result<BakeHlodRoots>
FindBakeHlodRoots(const material::IrModule& module,
                  const material::MaterialTraitsDesc& traits) noexcept;

} // namespace rocks::bake_material
