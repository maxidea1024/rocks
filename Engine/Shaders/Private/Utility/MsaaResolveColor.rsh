// MSAA 색 resolve 식이다(Docs/Design/Renderer 31.4절 RS8a — UE HdrCustomResolveShaders.usf Encode·
// Decode). 표본마다 c / (1 + luma(c))에 1/N을 곱해 더하고 합을 c / (1 − luma(합))로 되돌린다(luma는
// Rec.601, alpha는 단순 평균). MSAA resolve PS(MsaaResolve.rsf)와 장면 색 복사 PS의 표본별
// resolve(28.7절 RS5f)가 같은 식을 쓴다. CPU 참조는 C++ Renderer/MsaaResolve.h ResolveMsaaColor다.
// 텍스처 선언(표본 수 템플릿 인자)이 원문마다 달라 표본 Load 반복은 호출자가 하고 이 두 함수를 부른다:
//   float4 sum = float4(0.0, 0.0, 0.0, 0.0);
//   for (int index = 0; index < MSAA_SAMPLE_COUNT; ++index) {
//       MsaaResolveColorAccumulate(source.Load(pixel, index), MSAA_SAMPLE_COUNT, sum);
//   }
//   const float4 resolved = MsaaResolveColorFinish(sum);
#pragma once

#define MSAA_RESOLVE_LUMA_WEIGHTS float3(0.299, 0.587, 0.114)

float MsaaResolveLuma(float3 color) {
    return color.r * MSAA_RESOLVE_LUMA_WEIGHTS.r + color.g * MSAA_RESOLVE_LUMA_WEIGHTS.g +
           color.b * MSAA_RESOLVE_LUMA_WEIGHTS.b;
}

// 표본 하나(color)를 표본 수 sampleCount의 가중 합 sum에 더한다.
void MsaaResolveColorAccumulate(float4 color, int sampleCount, inout float4 sum) {
    const float weight = 1.0 / float(sampleCount);
    const float scale = 1.0 / (MsaaResolveLuma(color.rgb) + 1.0);
    sum.rgb += color.rgb * scale * weight;
    sum.a += color.a * weight;
}

// 가중 합을 resolve 색으로 되돌린다.
float4 MsaaResolveColorFinish(float4 sum) {
    const float restore = 1.0 / (1.0 - MsaaResolveLuma(sum.rgb));
    return float4(sum.rgb * restore, sum.a);
}
