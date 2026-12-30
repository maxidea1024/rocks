// 볼륨 라이트맵 texel의 디코딩 식이다(Docs/Design/Renderer 30.6.10절 RS7e4, UE VolumetricLightmapShared.ush·SHCommon.ush
// CalcDiffuseTransferSH3). CPU 디코딩(StaticLighting/Volume/VolumeLightmapDecode.h)과 같은 식이고 상수도 같다. 한쪽을
// 바꾸면 다른 쪽도 바꾼다. 자원을 읽지 않는 순수 함수뿐이다.
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"

static const float VolumeShBand0 = 0.282095;
static const float VolumeShBand1 = 0.488603;
static const float VolumeShBand2Cross = 1.092548;
static const float VolumeShBand2Zonal = 0.315392;
static const float VolumeShBand2Difference = 0.546274;

// 계수 1–4와 5–8의 역정규화 배율이다(굽기가 [−1, 1]에 담으려고 나눈 값 — zonal은 4배, 차는 2배까지 간다).
static const float4 VolumeShDenormalization0 =
    float4(VolumeShBand1, VolumeShBand1, VolumeShBand1, VolumeShBand2Cross) / VolumeShBand0;
static const float4 VolumeShDenormalization1 =
    float4(VolumeShBand2Cross, 4.0 * VolumeShBand2Zonal, VolumeShBand2Cross, 2.0 * VolumeShBand2Difference) /
    VolumeShBand0;

// 3차 SH 하나다. 계수 0, 1–4, 5–8이다.
struct VolumeSh3 {
    float band0;
    float4 coefficients0;
    float4 coefficients1;
};

// 색 채널 하나의 조도 SH다. ambient는 계수 0이고 texel 둘은 0–1 표본이다.
VolumeSh3 DecodeVolumeSh3(float ambient, float4 texel0, float4 texel1) {
    VolumeSh3 sh;
    sh.band0 = ambient;
    sh.coefficients0 = (texel0 * 2.0 - 1.0) * ambient * VolumeShDenormalization0;
    sh.coefficients1 = (texel1 * 2.0 - 1.0) * ambient * VolumeShDenormalization1;
    return sh;
}

// 2차까지만 쓰는 복원이다. 계수 0–3이고 texel은 그 채널의 첫 SH 층이다.
float4 DecodeVolumeSh2(float ambient, float4 texel) {
    return float4(ambient, (texel.xyz * 2.0 - 1.0) * ambient * VolumeShDenormalization0.xyz);
}

// 법선 쪽 반구의 cos 무게를 SH에 접은 값이다(UE CalcDiffuseTransferSH3, 지수 1). direction은 단위 벡터다.
VolumeSh3 VolumeDiffuseTransferSh3(float3 direction) {
    const float transfer0 = Pi;
    const float transfer1 = 2.0 * Pi / 3.0;
    const float transfer2 = 2.0 * Pi / 8.0;
    VolumeSh3 sh;
    sh.band0 = VolumeShBand0 * transfer0;
    sh.coefficients0 =
        float4(float3(-direction.y, direction.z, -direction.x) * (VolumeShBand1 * transfer1),
               direction.x * direction.y * (VolumeShBand2Cross * transfer2));
    sh.coefficients1 = float4(-VolumeShBand2Cross * direction.y * direction.z,
                              VolumeShBand2Zonal * (3.0 * direction.z * direction.z - 1.0),
                              -VolumeShBand2Cross * direction.x * direction.z,
                              VolumeShBand2Difference * (direction.x * direction.x - direction.y * direction.y)) *
                       transfer2;
    return sh;
}

// VolumeDiffuseTransferSh3의 앞 두 band다.
float4 VolumeDiffuseTransferSh2(float3 direction) {
    return float4(VolumeShBand0 * Pi,
                  float3(-direction.y, direction.z, -direction.x) * (VolumeShBand1 * (2.0 * Pi / 3.0)));
}

float DotVolumeSh3(VolumeSh3 left, VolumeSh3 right) {
    return left.band0 * right.band0 + dot(left.coefficients0, right.coefficients0) +
           dot(left.coefficients1, right.coefficients1);
}
