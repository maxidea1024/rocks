// 얇은 유리가 뒤의 빛에 곱하는 색이다(Docs/Design/Renderer 32.12절 RS9d2). 빛은 두 번의 Fresnel과, 비스듬할수록 길어지는
// 1 ÷ N·V만큼의 흡수를 받는다.
//
// 사용 예:
//   const float3 fresnel = FresnelSchlick(f0, 1.0, NoV);
//   const float3 behind = ThinTranslucentTransmittance(color, NoV, fresnel, opacity);
#pragma once

float3 ThinTranslucentTransmittance(float3 color, float NoV, float3 fresnel, float topCoverage) {
    const float3 absorbed = exp(log(color) * rcp(NoV));
    return (1.0 - fresnel) * absorbed * (1.0 - fresnel) * (1.0 - topCoverage);
}
