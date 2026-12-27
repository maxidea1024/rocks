// 반투명 구획의 투과 테이블이다(Docs/Design/RayScene 10.13.4·10.14.5절). C++ Renderer/RayOpacityTable.h와 같은 배치다. 작은
// 삼각형의 번호는 불투명도 테이블의 것(RayOpacityBitOf)을 쓴다. 구획 기록의 level은 한 변을 나눈 지수 + 1이다.
//
// 사용 예:
//   const uint2 packed = PackRayTransmission(MakeRayTransmissionCell(behind, roughness, f0));     // 평가하는 CS
//   const RayTransmissionCell cell = UnpackRayTransmission(packed);                               // 그림자 광선
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceTransparency.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 투과색을 재는 두께(cm)다. 속이 찬 유리는 소멸 계수 대신 이 두께의 투과색을 담는다.
static const float RayTransmissionDepth = 100.0;
// 담을 수 있는 가장 큰 굴절률이다.
static const float RayTransmissionMaxIor = 3.0;

// 작은 삼각형 하나다.
struct RayTransmissionCell {
    // RaySurfaceKind*다. 물은 테이블이 없다.
    uint kind;
    // 곧은 투과: 그대로 곱하는 색, 속이 찬 유리: 100 cm의 투과색, 얇은 유리: 판의 투과색이다.
    float3 color;
    // 아래는 유리만 쓴다. ior 0은 꺾이지 않는 판이다.
    float roughness;
    float f0;
    float ior;
    // 표면이 덮지 않아 그대로 지나는 비율과, 유리를 지나는 비율이다.
    float straight;
    float glass;
};

RayTransmissionCell MakeRayTransmissionCell(RaySurfaceTransparency behind, float roughness, float3 f0) {
    RayTransmissionCell cell;
    cell.kind = behind.kind;
    cell.color = behind.color;
    cell.roughness = roughness;
    cell.f0 = max(f0.x, max(f0.y, f0.z));
    cell.ior = behind.ior;
    cell.straight = 0.0;
    cell.glass = 1.0 - behind.coverage;
    if (behind.kind == RaySurfaceKindSolid) {
        cell.color = exp(-behind.color * RayTransmissionDepth);
        cell.straight = behind.detail;
        cell.glass *= 1.0 - behind.detail;
    } else if (behind.kind == RaySurfaceKindThin) {
        cell.straight = 1.0 - behind.detail;
        cell.glass *= behind.detail;
    }

    return cell;
}

uint PackRayTransmissionField(float value, uint number) {
    return EncodeUnorm(saturate(value), RayTransmissionFieldBits) << (number * RayTransmissionFieldBits);
}

float UnpackRayTransmissionField(uint packed, uint number) {
    return DecodeUnorm(ExtractBits(packed, number * RayTransmissionFieldBits, RayTransmissionFieldBits),
                       RayTransmissionFieldBits);
}

// 어두운 색의 단계를 촘촘히 두려고 제곱근을 담는다.
uint2 PackRayTransmission(RayTransmissionCell cell) {
    uint second = 0u;
    if (cell.kind != RaySurfaceKindStraight) {
        // 0은 꺾이지 않는 판이고, 1부터 63까지가 1부터 가장 큰 굴절률까지다.
        const uint last = (1u << RayTransmissionFieldBits) - 2u;
        const float range = saturate((cell.ior - 1.0) / (RayTransmissionMaxIor - 1.0));
        const uint ior = cell.ior > 0.0 ? 1u + uint(range * float(last) + 0.5) : 0u;
        second = PackRayTransmissionField(cell.roughness, 0u) | PackRayTransmissionField(sqrt(saturate(cell.f0)), 1u) |
                 (ior << (2u * RayTransmissionFieldBits)) | PackRayTransmissionField(cell.straight, 3u) |
                 PackRayTransmissionField(cell.glass, 4u) | (cell.kind << RayTransmissionKindShift);
    }

    return uint2(PackRGB10A2Unorm(float4(sqrt(saturate(cell.color)), 0.0)), second);
}

RayTransmissionCell UnpackRayTransmission(uint2 packed) {
    const float3 root = UnpackRGB10A2Unorm(packed.x).xyz;
    const float f0 = UnpackRayTransmissionField(packed.y, 1u);
    const uint last = (1u << RayTransmissionFieldBits) - 2u;
    const uint ior = ExtractBits(packed.y, 2u * RayTransmissionFieldBits, RayTransmissionFieldBits);
    RayTransmissionCell cell;
    cell.kind = packed.y >> RayTransmissionKindShift;
    cell.color = root * root;
    cell.roughness = UnpackRayTransmissionField(packed.y, 0u);
    cell.f0 = f0 * f0;
    cell.ior = ior != 0u ? 1.0 + (RayTransmissionMaxIor - 1.0) * (float(ior - 1u) / float(last)) : 0.0;
    cell.straight = UnpackRayTransmissionField(packed.y, 3u);
    cell.glass = UnpackRayTransmissionField(packed.y, 4u);
    return cell;
}

// 테이블의 첫 word에서 잰, 삼각형 primitive의 작은 삼각형 cell의 word다. subdivision은 level − 1이다.
uint RayTransmissionWordOf(uint primitive, uint cell, uint subdivision) {
    return ((primitive << (2u * subdivision)) + cell) * RayTransmissionWords;
}
