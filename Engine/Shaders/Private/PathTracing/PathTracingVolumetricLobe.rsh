// 볼륨 조명을 받는 반투명이 빛을 받는 lobe다(Docs/Design/RayScene 13.11절, UE PathTracingMedium.ush Volumetric_EvalMaterial).
// directionality가 0이면 모든 방향에서 고르게 받는다. 0.5부터는 법선의 반대쪽부터 받지 않게 되어 1이면 법선에서 120°까지, 2면
// 90°까지 코사인에 비례해 받는다. 값은 코사인의 일차식이고, 단위 구 위의 적분이 1이다. UE의 식은 1보다 작은 값에서 적분이 3.5%까지
// 어긋난다.
//
// 사용 예:
//   const float pdf = PathVolumetricLobe(directionality, dot(normal, toLight));
//   const float cosine = SamplePathVolumetricLobe(directionality, random);
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"

// 이보다 크면 받지 않는 방향이 있다.
static const float PathVolumetricOpenDirectionality = 0.5;

// 받지 않는 방향이 끝나는 코사인이다. directionality가 PathVolumetricOpenDirectionality보다 클 때만 부른다.
float PathVolumetricLobeStart(float directionality) {
    return directionality > 1.0 ? 0.5 * directionality - 1.0 : -0.5 / directionality;
}

float PathVolumetricLobe(float directionality, float cosine) {
    float value = 0.25 * (1.0 + 2.0 * directionality * cosine);
    if (directionality > PathVolumetricOpenDirectionality) {
        const float start = PathVolumetricLobeStart(directionality);
        value = max(cosine - start, 0.0) / ((1.0 - start) * (1.0 - start));
    }

    return value * InversePi;
}

// 고른 방향과 법선의 코사인이다.
float SamplePathVolumetricLobe(float directionality, float random) {
    float cosine;
    if (directionality > PathVolumetricOpenDirectionality) {
        const float start = PathVolumetricLobeStart(directionality);
        cosine = start + (1.0 - start) * sqrt(random);
    } else {
        // 0으로 나누지 않게 켤레를 곱한 근이다.
        const float opposite = 1.0 - 2.0 * directionality;
        const float root = sqrt(opposite * opposite + 8.0 * directionality * random);
        cosine = 2.0 * (2.0 * random + directionality - 1.0) / (1.0 + root);
    }

    return clamp(cosine, -1.0, 1.0);
}
