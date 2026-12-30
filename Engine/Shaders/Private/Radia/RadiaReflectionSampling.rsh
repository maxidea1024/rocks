// 표면에서 반사 광선의 방향을 고른다(Docs/Design/Renderer 37.5o절 5.2, Docs/Design/RayScene 8.4.7절). 화면의 반사와, 히트에서 한 번
// 더 튕기는 반사가 함께 쓴다. 자원을 읽지 않는다.
//
// 사용 예:
//   const float4 ray = SampleRadiaReflection(towardViewer, normal, roughness, random * float2(1.0 - bias, 1.0));
//   ... // ray.xyz = 방향, ray.w = 원뿔의 반각(라디안)
#pragma once

#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/Radia/RadiaReflectionMath.rsh"
#include "/Engine/Private/Shading/MicrofacetTerms.rsh"

// 이보다 매끈하면 거울 방향 하나다.
static const float RadiaReflectionMirrorRoughness = 0.001;

// 방향과 원뿔의 반각(라디안)이다. random.x를 1보다 작게 자르면 lobe의 꼬리를 뺀다(원판의 가장자리가 꼬리다).
float4 SampleRadiaReflection(float3 towardViewer, float3 normal, float roughness, float2 random) {
    float4 ray = float4(reflect(-towardViewer, normal), 0.0);
    [branch] if (roughness >= RadiaReflectionMirrorRoughness) {
        const float alpha = roughness * roughness;
        float3 tangent;
        float3 bitangent;
        BuildOrthonormalBasis(normal, tangent, bitangent);
        const float3 view = normalize(float3(dot(towardViewer, tangent), dot(towardViewer, bitangent),
                                             max(dot(towardViewer, normal), 1.0e-3)));
        const float3 microNormal = SampleGgxVisibleNormal(view, float2(alpha, alpha), random);
        const float viewDotHalf = max(dot(view, microNormal), 1.0e-4);
        const float pdf = GgxVisibleNormalPdf(SmithG1Ggx(alpha, view.z), viewDotHalf,
                                              DistributionGgx(alpha, microNormal.z), view.z) /
                          (4.0 * viewDotHalf);
        float3 local = 2.0 * viewDotHalf * microNormal - view;
        // 표면 아래로 간 방향은 되비친다.
        local.z = abs(local.z);
        ray = float4(normalize(local.x * tangent + local.y * bitangent + local.z * normal),
                     RadiaConeAngleOfPdf(pdf));
    }

    return ray;
}
