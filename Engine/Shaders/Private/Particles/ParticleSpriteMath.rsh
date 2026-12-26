// sprite 입자의 기저·모서리·SubUV 식이다(Docs/Design/Renderer 53.13절 FU13a — UE NiagaraSpriteVertexFactory.ush의
// GetTangents·ComputeBillboardUVs). 자원과 view를 읽지 않는 순수 함수만 둔다: ParticleSprite.rsh가 레코드와
// view 값을 넣어 부르고, Sandbox probe(ParticleSpriteProbes.rsf)가 CPU 기준과 대조한다.
#pragma once

#include "/Engine/Shared/ParticleSpriteRecordLayout.h"

// UE SafeNormalize다(아주 짧은 벡터만 줄어든다).
float3 ParticleSafeNormalize(float3 value) {
    return value / max(length(value), 0.000001);
}

float3 ParticleSafeNormalizeOr(float3 value, float3 fallback) {
    const float valueLength = length(value);
    return valueLength > 0.000001 ? value / max(valueLength, 0.000001) : fallback;
}

// 성분마다 0 이상이면 1, 아니면 −1이다(UE NoneZeroSign).
float2 ParticleNonZeroSign(float2 value) {
    return float2(value.x >= 0.0 ? 1.0 : -1.0, value.y >= 0.0 ? 1.0 : -1.0);
}

// ---- 기저 ----

struct ParticleSpriteBasis {
    float3 right;
    float3 up;
};

// view의 월드 축이다. planeFacing은 view 앞 방향의 반대다(그림자 view에서는 그림자 view의 앞 방향).
struct ParticleSpriteViewAxes {
    float3 right;
    float3 up;
    float3 planeFacing;
};

// 입자 하나의 방향 값이다. 방향은 모두 단위 월드 벡터이고 카메라는 원점이다.
struct ParticleSpriteOrientation {
    uint alignment;
    uint facing;
    float3 translatedPosition;
    float3 customFacing;
    float3 customAlignment;
    float3 direction;
    // 라디안이다.
    float rotation;
    // 거리 혼합의 (1 / 범위, 최소 거리² × 그 값)이다(UE CameraFacingBlend.yz).
    float2 distanceBlend;
};

// sprite의 오른쪽·위(UV +v) 축이다(UE GetTangents).
ParticleSpriteBasis ParticleSpriteAxes(ParticleSpriteViewAxes view, ParticleSpriteOrientation sprite) {
    const float3 cameraUp = -view.up;
    const float3 cameraVector = -sprite.translatedPosition;
    const float3 cameraDirection = ParticleSafeNormalize(cameraVector);
    const bool customFacingMode = sprite.facing == ParticleSpriteFacingCustomVector;
    const float3 facing = customFacingMode ? sprite.customFacing : cameraDirection;
    const float3 worldUp = float3(0.0, 0.0, 1.0);

    ParticleSpriteBasis basis;
    if (sprite.alignment != ParticleSpriteAlignmentUnaligned) {
        const float3 aligned =
            sprite.alignment == ParticleSpriteAlignmentCustom ? sprite.customAlignment : sprite.direction;
        basis.right = ParticleSafeNormalize(cross(facing, aligned));
        basis.up = customFacingMode ? cross(facing, basis.right) : -aligned;
    } else if (sprite.facing == ParticleSpriteFacingCameraDistanceBlend) {
        const float blend =
            saturate(dot(cameraVector, cameraVector) * sprite.distanceBlend.x - sprite.distanceBlend.y);
        const float3 right = cross(cameraDirection, worldUp);
        basis.right = lerp(right, view.right, blend);
        basis.up = lerp(cross(cameraDirection, right), cameraUp, blend);
    } else if (sprite.facing == ParticleSpriteFacingCameraPlane) {
        basis.right = ParticleSafeNormalize(cross(view.planeFacing, view.up));
        basis.up = cross(view.planeFacing, basis.right);
    } else if (customFacingMode) {
        basis.right = ParticleSafeNormalize(cross(facing, view.up));
        basis.up = cross(facing, basis.right);
    } else if (sprite.facing == ParticleSpriteFacingCameraPosition) {
        basis.right = ParticleSafeNormalize(cross(cameraDirection, worldUp));
        basis.up = cross(cameraDirection, basis.right);
    } else {
        basis.right = view.right;
        basis.up = cameraUp;
    }

    float sine;
    float cosine;
    sincos(sprite.rotation, sine, cosine);
    ParticleSpriteBasis rotated;
    rotated.right = basis.up * sine + basis.right * cosine;
    rotated.up = basis.up * cosine - basis.right * sine;
    return rotated;
}

// ---- 모서리 ----

// 사각형 정점 번호의 평면 위치다. 정점 0–3은 (0,0)·(0,1)·(1,1)·(1,0)이다.
float2 ParticleQuadCorner(uint vertexId) {
    const uint corner = vertexId & 3u;
    return float2(corner >= 2u ? 1.0 : 0.0, (corner == 1u || corner == 2u) ? 1.0 : 0.0);
}

// SubUV 프레임 번호다(음수와 전체 수를 넘는 값도 받는다). 정수로 나눈다 — 실수 fmod는 배수에서 나눗셈 오차로
// 앞 프레임을 줄 수 있다.
uint ParticleSubImageFrame(float4 subImageSize, float subImage) {
    const uint frameCount = max(uint(subImageSize.x * subImageSize.y + 0.5), 1u);
    return uint(max(subImage, 0.0)) % frameCount;
}

// cutout 정점 번호다. 한 방향만 뒤집히면 감긴 방향을 되돌린다. flip은 축마다 ±1이다. 정점 수가 2의 거듭제곱이어도
// 나머지로 쓴다: vertexId & (정점 수 - 1)은 정점 수를 4와 8에서 고른 자리에서 FXC가 마스크를 3으로 잘못 줄인다.
uint ParticleCutoutVertex(uint vertexId, uint cutoutVertices, float2 flip) {
    const uint cutoutVertex = vertexId % cutoutVertices;
    return flip.x * flip.y < 0.0 ? cutoutVertices - 1u - cutoutVertex : cutoutVertex;
}

// 뒤집힌 축의 cutout 평면 위치다.
float2 ParticleFlipShape(float2 shape, float2 flip) {
    return float2(flip.x < 0.0 ? 1.0 - shape.x : shape.x, flip.y < 0.0 ? 1.0 - shape.y : shape.y);
}

// 크기 부호와 UV scale을 적용한 UV다.
float2 ParticleTexturingUv(float2 position, float2 uvScale, float2 sizeSign) {
    return float2(0.5, 0.5) + (position - float2(0.5, 0.5)) * uvScale * sizeSign;
}

// SubUV 프레임 둘의 UV(xy·zw)다(UE의 SubImageA·B — 정수 경계의 정밀도 문제를 막으려고 0.5를 더한다).
// subImageSize는 (가로 수, 세로 수, 1 / 가로, 1 / 세로)다.
float4 ParticleSubUvs(float4 subImageSize, float subImage, float2 uv) {
    const float first = subImage - frac(subImage) + 0.5;
    const float second = first + 1.0;
    const float2 cellFirst = float2(floor(fmod(first, subImageSize.x)), floor(first * subImageSize.z));
    const float2 cellSecond = float2(floor(fmod(second, subImageSize.x)), floor(second * subImageSize.z));
    return float4((cellFirst + uv) * subImageSize.zw, (cellSecond + uv) * subImageSize.zw);
}

// sprite 평면 위 모서리의 중심에서의 이동이다.
float3 ParticleSpriteCornerOffset(ParticleSpriteBasis basis, float2 size, float2 uvPosition, float2 pivot) {
    const float2 extent = abs(size) * (uvPosition - pivot);
    return basis.right * extent.x + basis.up * extent.y;
}
