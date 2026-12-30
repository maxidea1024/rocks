// 두께가 없는 유리판이 되비추고 지나게 하는 빛의 비율이다(Docs/Design/RayScene 10.14.3절, UE ComputeThinSlabWeights). 판의 두
// 면 사이에서 되풀이해 반사하는 빛을 모두 더한다. 경로 추적만 쓴다. Raster는 한 번 지나는 빛만 센다
// (Shading/ThinTranslucentTransmittance.rsh).
//
// 사용 예:
//   const ThinSlabWeights slab = ComputeThinSlab(color, f0, NoV, ior);     // ior 0은 꺾이지 않는 판이다
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"

struct ThinSlabWeights {
    float3 reflected;
    float3 transmitted;
};

// color는 판을 똑바로 지날 때의 투과색이고, NoV는 0보다 커야 한다.
ThinSlabWeights ComputeThinSlab(float3 color, float3 f0, float NoV, float ior) {
    const float3 reflected = lerp(f0, saturate(50.0 * f0.g).xxx, Pow5(1.0 - NoV));
    // 똑바로 지날 때에 견준 판 안의 길이다. 꺾이면 비스듬해도 덜 길어진다.
    const float along = ior > 1.0 ? ior / sqrt(ior * ior - 1.0 + NoV * NoV) : 1.0 / NoV;
    const float3 absorbed = exp(log(clamp(color, 1.0e-8, 1.0)) * along);
    const float3 passed = absorbed * (1.0 - reflected);
    // 되풀이하는 반사는 등비수열이다.
    const float3 bounced = reflected * absorbed;
    const float3 series = 1.0 / max(1.0 - bounced * bounced, 1.0e-6);
    ThinSlabWeights result;
    result.reflected = reflected + reflected * passed * passed * series;
    result.transmitted = passed * (1.0 - reflected) * series;
    return result;
}

// 판을 지난 빛이 퍼지는 거칠기다. 굴절률이 1에 가까우면 거친 면도 빛을 퍼뜨리지 않는다(UE ComputeThinTransmittedRoughness).
float ThinSlabTransmittedRoughness(float roughness, float ior) {
    return ior > 0.0 ? roughness * sqrt(1.0 - min(ior, 1.0 / ior)) : roughness;
}
