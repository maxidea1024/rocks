#pragma once

#include <IgnisCore/Backend/BakeUnitFileHeader.h>
#include <IgnisCore/Volume/BakeVolumeAccumulator.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

// 단위 파일의 압축 전 본문 크기다.
namespace rocks::ignis {

// 라이트맵 누적 값 하나다: float 51개와 uint32 4개.
inline constexpr usize BakeTexelRecordBytes = 55 * sizeof(uint32);
// 정적 그림자의 광원 하나다: 번호·채널·상태.
inline constexpr usize BakeShadowLightRecordBytes = 3 * sizeof(uint32);
// 정적 그림자 본문의 광원 수와 채널 bit다.
inline constexpr usize BakeShadowCountBytes = 2 * sizeof(uint32);

// 깊이 맵의 행렬이다.
inline constexpr usize BakeDepthMatrixBytes = 16 * sizeof(double);

// 볼륨 표본점 하나다: 반구마다 float 57개와 uint32 3개, 가림 수 uint32 2개.
inline constexpr usize BakeVolumePointRecordBytes =
    (BakeVolumeHemisphereCount * (2 * VolumeLightmapShCoefficientCount * 3 + 3 + 3) + 2) *
    sizeof(uint32);

// header의 단위에서 나올 수 있는 가장 큰 본문이다. lightCount는 장면의 광원 수다(정적 그림자만
// 쓴다).
constexpr uint64 MaxBakeUnitBodyBytes(const BakeUnitFileHeader& header,
                                      uint32 lightCount) noexcept {
    const uint64 texels = header.unit.rect.TexelCount();
    switch (header.unit.kind) {
    case BakeWorkUnitKind::Lightmap:
        return texels * header.hemispheres * BakeTexelRecordBytes;
    case BakeWorkUnitKind::StaticShadow:
        return BakeShadowCountBytes + uint64{lightCount} * BakeShadowLightRecordBytes +
               texels * StaticShadowChannelCount * sizeof(float);
    case BakeWorkUnitKind::VolumeBricks:
        return uint64{header.unit.brickCount} * BakeVolumeBrickPoints * BakeVolumePointRecordBytes;
    case BakeWorkUnitKind::ShadowDepthMap:
        break;
    }

    return BakeDepthMatrixBytes + texels * sizeof(uint16);
}

} // namespace rocks::ignis
