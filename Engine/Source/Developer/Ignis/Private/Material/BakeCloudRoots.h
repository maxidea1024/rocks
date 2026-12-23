#pragma once

#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

class IrModule;
struct IrResult;

} // namespace rocks::material

// 구름 용도가 쓰는 진입점 결과다(Docs/Design/Ignis 14.13.3절). 추적 셰이더가 읽는 표면 칸 넷과
// 고급 볼륨 출력 일곱이다.
namespace rocks::bake_material {

// 고급 볼륨 출력(VolumetricAdvancedMaterialOutput0–6)의 수와 뜻이다.
inline constexpr uint32 BakeCloudOutputs = 7;
inline constexpr uint32 BakeCloudPhaseG = 0;
inline constexpr uint32 BakeCloudPhaseG2 = 1;
inline constexpr uint32 BakeCloudPhaseBlend = 2;
inline constexpr uint32 BakeCloudMultiScatteringScattering = 3;
inline constexpr uint32 BakeCloudMultiScatteringExtinction = 4;
inline constexpr uint32 BakeCloudMultiScatteringPhase = 5;
inline constexpr uint32 BakeCloudConservativeDensity = 6;

struct BakeCloudRoots {
    // 소멸(1/m), albedo, 발광(Float3), AO(Float1)다. 결과가 없으면 NoIrValue다.
    material::IrValueId extinction = material::NoIrValue;
    material::IrValueId albedo = material::NoIrValue;
    material::IrValueId emissive = material::NoIrValue;
    material::IrValueId ambientOcclusion = material::NoIrValue;
    // 고급 출력(Float4)이다. 고급 출력 노드가 없으면 모두 NoIrValue다.
    material::IrValueId outputs[BakeCloudOutputs] = {
        material::NoIrValue, material::NoIrValue, material::NoIrValue, material::NoIrValue,
        material::NoIrValue, material::NoIrValue, material::NoIrValue};
};

// result가 구름 용도의 뿌리인지다.
bool IsBakeCloudResult(const material::IrResult& result) noexcept;

// module에서 구름 뿌리를 찾는다. 오류: 값 번호가 범위 밖이거나 형이 다름(InvalidArgument).
Result<BakeCloudRoots> FindBakeCloudRoots(const material::IrModule& module) noexcept;

} // namespace rocks::bake_material
