// 열린 쪽을 나타내는 원뿔과 반사 원뿔이 겹치는 비율이다(Docs/Design/Renderer 37.5o절 4.3, UE DiffuseIndirectComposite.usf
// CalculateSpecularOcclusion, Oat·Sander, "Ambient Aperture Lighting", 2007). 자원을 읽지 않는다.
#pragma once

#include "/Engine/Private/Math/ScalarMath.rsh"

// 반사 원뿔이 이 거칠기보다 좁아지지 않는다.
static const float RadiaSpecularConeMinRoughness = 0.1;
// 열린 원뿔의 반각(라디안)이 이보다 좁으면 다 가린 것이다. 폭에 걸쳐 바뀐다.
static const float RadiaSpecularClosedAngle = 0.1;
static const float RadiaSpecularClosedFade = 0.2;

// 반각이 first, second이고 축 사이의 각이 apart인 두 원뿔이 겹치는 정도다. 하나가 다른 하나를 품으면 1, 떨어지면 0이다.
float RadiaConeOverlap(float first, float second, float apart) {
    const float difference = abs(first - second);
    return smoothstep(0.0, 1.0, 1.0 - saturate((apart - difference) / max(first + second - difference, 1.0e-4)));
}

// openDirection은 열린 쪽의 방향 × 열린 비율, reflection은 단위 벡터다.
float RadiaSpecularVisibility(float3 openDirection, float3 reflection, float roughness) {
    const float open = length(openDirection);
    const float cosine = dot(openDirection, reflection) / max(open, 1.0e-3);
    const float openAngle = saturate(open) * Pi;
    const float overlap = RadiaConeOverlap(max(roughness, RadiaSpecularConeMinRoughness) * Pi, openAngle,
                                           acos(clamp(cosine, -1.0, 1.0)));
    return overlap * saturate((openAngle - RadiaSpecularClosedAngle) / RadiaSpecularClosedFade);
}
