#pragma once

#include <IgnisCore/Backend/BakeUnitFileHeader.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

// 단위 파일의 압축 전 본문 크기다.
namespace rocks::ignis {

// 라이트맵 누적 값 하나다: float 51개와 uint32 4개.
inline constexpr usize BakeTexelRecordBytes = 55 * sizeof(uint32);
// 정적 그림자의 광원 하나다: 번호·채널·상태.
inline constexpr usize BakeShadowLightRecordBytes = 3 * sizeof(uint32);
// 정적 그림자 본문의 광원 수와 채널 bit다.
inline constexpr usize BakeShadowCountBytes = 2 * sizeof(uint32);

// header의 단위에서 나올 수 있는 가장 큰 본문이다. lightCount는 장면의 광원 수다.
constexpr uint64 MaxBakeUnitBodyBytes(const BakeUnitFileHeader& header,
                                      uint32 lightCount) noexcept {
    const uint64 texels = header.unit.rect.TexelCount();
    return header.unit.kind == BakeWorkUnitKind::Lightmap
               ? texels * header.hemispheres * BakeTexelRecordBytes
               : BakeShadowCountBytes + uint64{lightCount} * BakeShadowLightRecordBytes +
                     texels * StaticShadowChannelCount * sizeof(float);
}

} // namespace rocks::ignis
