// 볼륨 라이트맵 CPU 표본(Docs/Design/Renderer 30.6.10절 — UE VolumetricLightmapShared.ush).
#include <StaticLighting/Volume/SampleVolumeLightmap.h>

#include <Core/Assert.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Volume/VolumeLightmapDecode.h>
#include <StaticLighting/Volume/VolumeLightmapFilteredTexel.h>

namespace rocks {

namespace sample_volume_lightmap_cpp {

// 범위 안 비율의 위쪽 끝이다(UE .99f — 1이면 마지막 칸을 넘어간다).
constexpr double MaximumVolumeRatio = 0.99;
constexpr usize IndirectionTexelBytes = 4;
constexpr usize FourByteTexelBytes = 4;
constexpr float UnormMaximum = 255.0f;
constexpr uint32 AxisCorners = 2;
// 없는 하늘 층의 값이다(위쪽, 가림 없음).
constexpr Color OpenSkyTexel(128, 128, 255, 255);

// 한 축의 거르기다: 이웃 texel 둘과 뒤쪽의 가중치다.
struct AxisFilter {
    int32 texels[AxisCorners];
    double weight;
};

// texel 좌표 coordinate(texel 중심이 n + 0.5)의 거르기다. 가장자리 밖은 끝 texel이다.
AxisFilter FilterAxis(double coordinate, int32 extent) noexcept {
    const double shifted = coordinate - 0.5;
    const double low = platform::PlatformMath::Floor(shifted);
    const int32 first = static_cast<int32>(low);
    return AxisFilter{{math::Clamp(first, 0, extent - 1), math::Clamp(first + 1, 0, extent - 1)},
                      shifted - low};
}

usize TexelIndex(const IntVec3& position, const IntVec3& dimensions) noexcept {
    return (static_cast<usize>(position.z) * static_cast<usize>(dimensions.y) +
            static_cast<usize>(position.y)) *
               static_cast<usize>(dimensions.x) +
           static_cast<usize>(position.x);
}

Vec4 ColorTexel(const VolumeLightmapLayerView& layer, usize texel, const Color& missing) noexcept {
    Color color = missing;
    if (!layer.texels.IsEmpty()) {
        const uint8* bytes = layer.texels.Data() + texel * FourByteTexelBytes;
        color = layer.format == graphics::PixelFormat::BGRA8Unorm
                    ? Color(bytes[2], bytes[1], bytes[0], bytes[3])
                    : Color(bytes[0], bytes[1], bytes[2], bytes[3]);
    }

    return Vec4(
        static_cast<float>(color.r) / UnormMaximum, static_cast<float>(color.g) / UnormMaximum,
        static_cast<float>(color.b) / UnormMaximum, static_cast<float>(color.a) / UnormMaximum);
}

Vec3 AmbientTexel(const VolumeLightmapLayerView& layer, usize texel) noexcept {
    const uint8* bytes = layer.texels.Data() + texel * FourByteTexelBytes;
    const uint32 bits = static_cast<uint32>(bytes[0]) | (static_cast<uint32>(bytes[1]) << 8) |
                        (static_cast<uint32>(bytes[2]) << 16) |
                        (static_cast<uint32>(bytes[3]) << 24);
    return Float3Packed::FromBits(bits).ToVector();
}

// 벽돌 atlas의 texel 좌표에서 삼선형으로 거른다.
VolumeLightmapFilteredTexel FilterBricks(const VolumeLightmapView& view,
                                         const Vec3d& coordinate) noexcept {
    const IntVec3& dimensions = view.brickDataDimensions;
    const AxisFilter x = FilterAxis(coordinate.x, dimensions.x);
    const AxisFilter y = FilterAxis(coordinate.y, dimensions.y);
    const AxisFilter z = FilterAxis(coordinate.z, dimensions.z);
    VolumeLightmapFilteredTexel result;
    result.directionalLightShadowing = 0.0f;
    for (uint32 corner = 0; corner < AxisCorners * AxisCorners * AxisCorners; ++corner) {
        const uint32 cornerX = corner & 1u;
        const uint32 cornerY = (corner >> 1u) & 1u;
        const uint32 cornerZ = (corner >> 2u) & 1u;
        const float weight = static_cast<float>((cornerX != 0 ? x.weight : 1.0 - x.weight) *
                                                (cornerY != 0 ? y.weight : 1.0 - y.weight) *
                                                (cornerZ != 0 ? z.weight : 1.0 - z.weight));
        const usize texel = TexelIndex(
            IntVec3(x.texels[cornerX], y.texels[cornerY], z.texels[cornerZ]), dimensions);
        result.ambient = result.ambient + AmbientTexel(view.ambientVector, texel) * weight;
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            result.shCoefficients[layer] =
                result.shCoefficients[layer] +
                ColorTexel(view.shCoefficients[layer], texel, Color()) * weight;
        }

        const Vec4 sky = ColorTexel(view.skyBentNormal, texel, OpenSkyTexel);
        result.skyBentNormal = result.skyBentNormal + Vec3(sky.x, sky.y, sky.z) * weight;
        result.directionalLightShadowing +=
            weight *
            (view.directionalLightShadowing.texels.IsEmpty()
                 ? 1.0f
                 : static_cast<float>(view.directionalLightShadowing.texels[texel]) / UnormMaximum);
    }

    return result;
}

double Fraction(double value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

} // namespace sample_volume_lightmap_cpp

VolumeLightmapSample SampleVolumeLightmap(const VolumeLightmapView& view,
                                          const Vec3d& position) noexcept {
    using namespace sample_volume_lightmap_cpp;
    const Vec3d size = view.bounds.max - view.bounds.min;
    const Vec3d offset = position - view.bounds.min;
    const Vec3d cell(math::Clamp(offset.x / size.x, 0.0, MaximumVolumeRatio) *
                         static_cast<double>(view.indirectionDimensions.x),
                     math::Clamp(offset.y / size.y, 0.0, MaximumVolumeRatio) *
                         static_cast<double>(view.indirectionDimensions.y),
                     math::Clamp(offset.z / size.z, 0.0, MaximumVolumeRatio) *
                         static_cast<double>(view.indirectionDimensions.z));
    const usize cellIndex = TexelIndex(
        IntVec3(static_cast<int32>(cell.x), static_cast<int32>(cell.y), static_cast<int32>(cell.z)),
        view.indirectionDimensions);
    ROCKS_ASSERT((cellIndex + 1) * IndirectionTexelBytes <= view.indirection.Size());
    const uint8* entry = view.indirection.Data() + cellIndex * IndirectionTexelBytes;
    const double brickCells = static_cast<double>(entry[3]);
    ROCKS_ASSERT(entry[3] != 0);
    const double brickSize = static_cast<double>(view.brickSize);
    const auto brickCoordinate = [brickCells, brickSize](uint8 brick, double cellAxis) noexcept {
        return static_cast<double>(brick) * (brickSize + 1.0) +
               Fraction(cellAxis / brickCells) * brickSize + 0.5;
    };
    return DecodeVolumeLightmapTexel(FilterBricks(view, Vec3d(brickCoordinate(entry[0], cell.x),
                                                              brickCoordinate(entry[1], cell.y),
                                                              brickCoordinate(entry[2], cell.z))));
}

} // namespace rocks
