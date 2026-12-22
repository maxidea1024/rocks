#include "BakeTextureSample.h"

#include <IgnisCore/Texture/BakeCube.h>
#include <IgnisCore/Texture/BakeTextureBlend.h>

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::bake_texture {

namespace bake_texture_sample_file {

namespace {

using material::IrTextureKind;

// Border 색을 읽는 texel 번호다.
constexpr int64 BorderTexel = -1;
// Clamp·Border 좌표를 자르는 범위다(D3D — 이 밖은 크기 1 mip에서도 늘 범위 밖이다).
constexpr double ClampedCoordinate = 10.0;
// cube 배열 좌표에서 cube 번호의 자리와 Texture2DArray 좌표에서 층의 자리다.
constexpr uint32 CubeIndexCoordinate = 3;
constexpr uint32 LayerCoordinate = 2;

// 한 축에서 읽는 texel 둘과 무게다(점 표본이면 weight 0이고 first만 쓴다).
struct AxisTexels {
    int64 first = 0;
    int64 second = 0;
    float weight = 0.0f;
};

// 주소 방식을 texel 번호에 적용한다(범위 밖 Border는 BorderTexel).
int64 AddressTexel(int64 index, int64 size, TextureAddress address) noexcept {
    switch (address) {
    case TextureAddress::Wrap: {
        const int64 wrapped = index % size;
        return wrapped < 0 ? wrapped + size : wrapped;
    }
    case TextureAddress::Mirror: {
        const int64 period = size * 2;
        const int64 remainder = index % period;
        const int64 folded = remainder < 0 ? remainder + period : remainder;
        return folded < size ? folded : period - 1 - folded;
    }
    case TextureAddress::Border:
        return index < 0 || index >= size ? BorderTexel : index;
    case TextureAddress::Clamp:
        break;
    }

    return index < 0 ? 0 : (index >= size ? size - 1 : index);
}

// 좌표를 texel 번호가 int64에 드는 범위로 줄인다. Wrap·Mirror는 주기 하나 안으로 옮기고(binary64
// 뺄셈이라 float 좌표에서 정확하다), Clamp·Border는 자른다.
double ReduceCoordinate(double coordinate, TextureAddress address) noexcept {
    if (coordinate != coordinate) {
        return 0.0;
    }

    if (address == TextureAddress::Clamp || address == TextureAddress::Border) {
        return math::Clamp(coordinate, -ClampedCoordinate, ClampedCoordinate);
    }

    if (!math::IsFinite(coordinate)) {
        return 0.0;
    }

    const double period = address == TextureAddress::Mirror ? 2.0 : 1.0;
    return coordinate - period * deterministic::Floor(coordinate / period);
}

AxisTexels ResolveAxis(double coordinate, uint32 size, TextureAddress address,
                       bool linear) noexcept {
    const double scaled = ReduceCoordinate(coordinate, address) * size;
    const double position = linear ? scaled - 0.5 : scaled;
    const double base = deterministic::Floor(position);
    const int64 index = static_cast<int64>(base);
    AxisTexels axis;
    axis.first = AddressTexel(index, size, address);
    axis.second = linear ? AddressTexel(index + 1, size, address) : axis.first;
    axis.weight = linear ? static_cast<float>(position - base) : 0.0f;
    return axis;
}

LinearColor FetchTexel(const BakeTexture& texture, const BakeTextureMip& mip,
                       const BakeTextureSampler& sampler, int64 plane, int64 x, int64 y) noexcept {
    if (plane == BorderTexel || x == BorderTexel || y == BorderTexel) {
        return sampler.border;
    }

    return texture.Texel(mip, static_cast<uint32>(plane), static_cast<uint32>(x),
                         static_cast<uint32>(y));
}

// 한 평면(slice 또는 깊이)을 표본한다.
LinearColor SamplePlane(const BakeTexture& texture, const BakeTextureMip& mip,
                        const BakeTextureSampler& sampler, int64 plane, const AxisTexels& x,
                        const AxisTexels& y) noexcept {
    const auto row = [&](int64 line) noexcept {
        const LinearColor first = FetchTexel(texture, mip, sampler, plane, x.first, line);
        return x.weight == 0.0f
                   ? first
                   : BlendBakeTexel(first, FetchTexel(texture, mip, sampler, plane, x.second, line),
                                    x.weight);
    };
    const LinearColor top = row(y.first);
    return y.weight == 0.0f ? top : BlendBakeTexel(top, row(y.second), y.weight);
}

// 층(또는 cube) 번호다: 가장 가까운 정수(0.5는 짝수 쪽)를 [0, count − 1]로 자른다. NaN은 0이다.
uint32 LayerOf(float coordinate, uint32 count) noexcept {
    const double last = static_cast<double>(count - 1);
    if (coordinate != coordinate) {
        return 0;
    }

    return static_cast<uint32>(
        deterministic::RoundHalfEven(math::Clamp(static_cast<double>(coordinate), 0.0, last)));
}

bool IsCube(const BakeTexture& texture) noexcept {
    return texture.kind == IrTextureKind::TextureCube ||
           texture.kind == IrTextureKind::TextureCubeArray;
}

// cube 표본이 읽는 첫 면(slice 번호)이다.
uint32 FirstCubeFace(const BakeTexture& texture, const float* coordinates) noexcept {
    return texture.kind == IrTextureKind::TextureCubeArray
               ? LayerOf(coordinates[CubeIndexCoordinate], texture.slices / BakeCubeFaces) *
                     BakeCubeFaces
               : 0;
}

uint32 ArrayLayer(const BakeTexture& texture, const float* coordinates) noexcept {
    return texture.kind == IrTextureKind::Texture2DArray
               ? LayerOf(coordinates[LayerCoordinate], texture.slices)
               : 0;
}

LinearColor SampleMip(const BakeTexture& texture, const BakeTextureSampler& sampler,
                      const float* coordinates, usize level) noexcept {
    const BakeTextureMip& mip = texture.mips[level];
    if (IsCube(texture)) {
        const BakeCubePoint point =
            BakeCubePointOf(Vec3d(coordinates[0], coordinates[1], coordinates[2]));
        const LinearColor& faces = texture.Texel(mip, FirstCubeFace(texture, coordinates), 0, 0);
        return SampleBakeCubeMip(&faces, mip.sizeX, point, sampler.filter);
    }

    const bool linear = sampler.filter != BakeTextureFilter::Point;
    const AxisTexels x = ResolveAxis(coordinates[0], mip.sizeX, sampler.addressU, linear);
    const AxisTexels y = ResolveAxis(coordinates[1], mip.sizeY, sampler.addressV, linear);
    if (texture.kind != IrTextureKind::Texture3D) {
        return SamplePlane(texture, mip, sampler, ArrayLayer(texture, coordinates), x, y);
    }

    const AxisTexels z = ResolveAxis(coordinates[2], mip.sizeZ, sampler.addressW, linear);
    const LinearColor lower = SamplePlane(texture, mip, sampler, z.first, x, y);
    return z.weight == 0.0f
               ? lower
               : BlendBakeTexel(lower, SamplePlane(texture, mip, sampler, z.second, x, y),
                                z.weight);
}

float Channel(const LinearColor& color, uint32 channel) noexcept {
    const float channels[] = {color.r, color.g, color.b, color.a};
    return channels[channel];
}

// 미분 벡터 길이의 제곱이다.
double SquaredLength(const Vec3d& vector) noexcept {
    return vector.x * vector.x + vector.y * vector.y + vector.z * vector.z;
}

// cube 면 좌표의 미분을 texel 단위로 바꾼 값이다: ∂(sc / ma) = (∂sc · ma − sc · ∂ma) / ma², 크기는
// 한 변의 반이다(면 좌표가 [−1, 1]).
Vec3d CubeFootprint(uint32 face, const Vec3d& axes, const float* derivative,
                    double halfSize) noexcept {
    const Vec3d change = BakeCubeFaceAxes(face, Vec3d(derivative[0], derivative[1], derivative[2]));
    const double scale = halfSize / (axes.z * axes.z);
    return Vec3d((change.x * axes.z - axes.x * change.z) * scale,
                 (change.y * axes.z - axes.y * change.z) * scale, 0.0);
}

} // namespace

} // namespace bake_texture_sample_file

double BakeTextureLod(const BakeTexture& texture, const float* coordinates, const float* ddx,
                      const float* ddy) noexcept {
    using namespace bake_texture_sample_file;
    const BakeTextureMip& top = texture.mips[0];
    double horizontal = 0.0;
    double vertical = 0.0;
    if (IsCube(texture)) {
        const Vec3d direction(coordinates[0], coordinates[1], coordinates[2]);
        const uint32 face = BakeCubePointOf(direction).face;
        const Vec3d axes = BakeCubeFaceAxes(face, direction);
        const double halfSize = 0.5 * top.sizeX;
        horizontal = SquaredLength(CubeFootprint(face, axes, ddx, halfSize));
        vertical = SquaredLength(CubeFootprint(face, axes, ddy, halfSize));
    } else {
        const bool volume = texture.kind == material::IrTextureKind::Texture3D;
        const auto footprint = [&](const float* derivative) noexcept {
            const double depth = volume ? static_cast<double>(derivative[2]) * top.sizeZ : 0.0;
            return SquaredLength(Vec3d(static_cast<double>(derivative[0]) * top.sizeX,
                                       static_cast<double>(derivative[1]) * top.sizeY, depth));
        };
        horizontal = footprint(ddx);
        vertical = footprint(ddy);
    }

    // NaN 미분은 NaN 수준으로 넘긴다(표본이 0으로 본다).
    if (horizontal != horizontal) {
        return horizontal;
    }

    if (vertical != vertical) {
        return vertical;
    }

    constexpr double HalfForSquare = 0.5;
    return HalfForSquare * deterministic::Log2(math::Max(horizontal, vertical));
}

LinearColor SampleBakeTexture(const BakeTexture& texture, const BakeTextureSampler& sampler,
                              const float* coordinates, double lod) noexcept {
    using namespace bake_texture_sample_file;
    const usize last = texture.mips.Size() - 1;
    // NaN은 첫 비교가 거짓이라 0이다.
    const double level = lod > 0.0 ? math::Min(lod, static_cast<double>(last)) : 0.0;
    if (sampler.filter != BakeTextureFilter::Trilinear) {
        constexpr double NearestMipOffset = 0.5;
        const usize nearest = static_cast<usize>(deterministic::Floor(level + NearestMipOffset));
        return SampleMip(texture, sampler, coordinates, nearest);
    }

    const double base = deterministic::Floor(level);
    const usize first = static_cast<usize>(base);
    const float weight = static_cast<float>(level - base);
    const LinearColor lower = SampleMip(texture, sampler, coordinates, first);
    return weight == 0.0f || first == last
               ? lower
               : BlendBakeTexel(lower, SampleMip(texture, sampler, coordinates, first + 1), weight);
}

LinearColor GatherBakeTexture(const BakeTexture& texture, const BakeTextureSampler& sampler,
                              const float* coordinates, uint32 channel) noexcept {
    using namespace bake_texture_sample_file;
    const BakeTextureMip& mip = texture.mips[0];
    if (IsCube(texture)) {
        const BakeCubePoint point =
            BakeCubePointOf(Vec3d(coordinates[0], coordinates[1], coordinates[2]));
        const LinearColor& faces = texture.Texel(mip, FirstCubeFace(texture, coordinates), 0, 0);
        const double extent = mip.sizeX;
        const int64 x =
            static_cast<int64>(deterministic::Floor((point.u + 1.0) * 0.5 * extent - 0.5));
        const int64 y =
            static_cast<int64>(deterministic::Floor((point.v + 1.0) * 0.5 * extent - 0.5));
        const auto read = [&](int64 texelX, int64 texelY) noexcept {
            return Channel(FetchBakeCubeTexel(&faces, mip.sizeX, point.face, texelX, texelY),
                           channel);
        };
        return LinearColor(read(x, y + 1), read(x + 1, y + 1), read(x + 1, y), read(x, y));
    }

    const AxisTexels x = ResolveAxis(coordinates[0], mip.sizeX, sampler.addressU, true);
    const AxisTexels y = ResolveAxis(coordinates[1], mip.sizeY, sampler.addressV, true);
    const int64 plane = ArrayLayer(texture, coordinates);
    const auto read = [&](int64 texelX, int64 texelY) noexcept {
        return Channel(FetchTexel(texture, mip, sampler, plane, texelX, texelY), channel);
    };
    return LinearColor(read(x.first, y.second), read(x.second, y.second), read(x.second, y.first),
                       read(x.first, y.first));
}

} // namespace rocks::bake_texture
