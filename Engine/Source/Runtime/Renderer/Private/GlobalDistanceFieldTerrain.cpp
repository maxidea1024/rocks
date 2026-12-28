#include <Renderer/GlobalDistanceFieldTerrain.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <Renderer/TerrainFieldScene.h>
#include <Shared/GlobalDistanceFieldLayout.h>

// 전역 거리장에 넣는 지형의 값과 CPU 짝이다(Docs/Design/Renderer 37.5s절 3).
namespace rocks::render {

static_assert(GlobalFieldTerrainRowFloat4s == GlobalDistanceFieldTerrainFloat4Count);

namespace {

using shader::ShaderFloat4;

constexpr double GlobalFieldTerrainHoleWeight = 0.5;

ShaderFloat4 TerrainFieldFloat4(double x, double y, double z, double w) noexcept {
    return ShaderFloat4{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
                        static_cast<float>(w)};
}

double TerrainFieldDot(const ShaderFloat4& row, const Vec3d& value) noexcept {
    return row.x * value.x + row.y * value.y + row.z * value.z;
}

// 셰이더의 GlobalFieldTerrain과 같은 값을 읽는 계산기다.
class TerrainFieldReader {
public:
    TerrainFieldReader(const ShaderFloat4* row, const GlobalFieldTerrainImages& images) noexcept
        : row_(row), images_(images), texels_(row[GlobalDistanceFieldTerrainTexels]),
          quads_(row[GlobalDistanceFieldTerrainQuads]) {
    }

    double Side() const noexcept {
        return static_cast<double>(quads_.y) * quads_.z;
    }

    double Height(double x, double y) const noexcept {
        const Vec2d subsection = Subsection(x, y);
        const double largest = math::Round(static_cast<double>(quads_.x) * quads_.y);
        const double texelX = math::Clamp((x - subsection.x * quads_.y) * quads_.x, 0.0, largest);
        const double texelY = math::Clamp((y - subsection.y * quads_.y) * quads_.x, 0.0, largest);
        const double last = math::Max(largest - 1.0, 0.0);
        const double lowerX = math::Min(math::Floor(texelX), last);
        const double lowerY = math::Min(math::Floor(texelY), last);
        const int64 originX =
            static_cast<int64>(texels_.x + subsection.x * texels_.z + lowerX + 0.5);
        const int64 originY =
            static_cast<int64>(texels_.y + subsection.y * texels_.w + lowerY + 0.5);
        const int64 step = largest > 0.0 ? 1 : 0;
        const double top = math::Lerp(TexelHeight(originX, originY),
                                      TexelHeight(originX + step, originY), texelX - lowerX);
        const double bottom =
            math::Lerp(TexelHeight(originX, originY + step),
                       TexelHeight(originX + step, originY + step), texelX - lowerX);
        return math::Lerp(top, bottom, texelY - lowerY);
    }

    bool IsHole(double x, double y) const noexcept {
        if (quads_.w < 0.0f || images_.holes.IsEmpty()) {
            return false;
        }

        const ShaderFloat4& scaleBias = row_[GlobalDistanceFieldTerrainHoleScaleBias];
        const ShaderFloat4& offset = row_[GlobalDistanceFieldTerrainHoleOffset];
        const Vec2d subsection = Subsection(x, y);
        const double u =
            (x - subsection.x * quads_.y) * scaleBias.x + scaleBias.z + subsection.x * offset.x;
        const double v =
            (y - subsection.y * quads_.y) * scaleBias.y + scaleBias.w + subsection.y * offset.y;
        const double column = u * images_.holesWidth - 0.5;
        const double line = v * images_.holesHeight - 0.5;
        const double lowerColumn = math::Floor(column);
        const double lowerLine = math::Floor(line);
        const int64 left = static_cast<int64>(lowerColumn);
        const int64 top = static_cast<int64>(lowerLine);
        const double upper =
            math::Lerp(HoleWeight(left, top), HoleWeight(left + 1, top), column - lowerColumn);
        const double lower = math::Lerp(HoleWeight(left, top + 1), HoleWeight(left + 1, top + 1),
                                        column - lowerColumn);
        return math::Lerp(upper, lower, line - lowerLine) >= GlobalFieldTerrainHoleWeight;
    }

    // local 벡터를 world 벡터로 바꾼다.
    Vec3d Vector(const Vec3d& local) const noexcept {
        const ShaderFloat4* rows = row_ + GlobalDistanceFieldTerrainLocalToWorld;
        return Vec3d(TerrainFieldDot(rows[0], local), TerrainFieldDot(rows[1], local),
                     TerrainFieldDot(rows[2], local));
    }

private:
    Vec2d Subsection(double x, double y) const noexcept {
        return Vec2d(math::Clamp(math::Floor(x / quads_.y), 0.0, quads_.z - 1.0),
                     math::Clamp(math::Floor(y / quads_.y), 0.0, quads_.z - 1.0));
    }

    // heightmap은 BGRA라 R이 셋째, G가 둘째 byte다.
    double TexelHeight(int64 x, int64 y) const noexcept {
        const usize index =
            static_cast<usize>(y * static_cast<int64>(images_.heightmapWidth) + x) * 4;
        if (x < 0 || y < 0 || index + 3 >= images_.heightmap.Size()) {
            return 0.0;
        }

        const double packed = images_.heightmap[index + 2] * 256.0 + images_.heightmap[index + 1];
        return (packed - 32768.0) / 128.0;
    }

    double HoleWeight(int64 x, int64 y) const noexcept {
        // channel R·G·B·A가 놓인 byte다.
        constexpr usize ChannelByte[] = {2, 1, 0, 3};
        const int64 column = math::Clamp<int64>(x, 0, int64{images_.holesWidth} - 1);
        const int64 line = math::Clamp<int64>(y, 0, int64{images_.holesHeight} - 1);
        const usize index =
            static_cast<usize>(line * static_cast<int64>(images_.holesWidth) + column) * 4;
        return images_.holes[index + ChannelByte[static_cast<usize>(quads_.w)]] / 255.0;
    }

    const ShaderFloat4* row_;
    const GlobalFieldTerrainImages& images_;
    ShaderFloat4 texels_;
    ShaderFloat4 quads_;
};

} // namespace

void PackGlobalFieldTerrain(const TerrainFieldEntry& entry, const Vec3d& center, double thickness,
                            ShaderFloat4* out) noexcept {
    // 스트리밍으로 앞 mip이 빠졌으면 읽는 첫 mip은 원래의 lodBias번째 mip이다.
    const uint32 vertices = entry.subsectionQuads + 1;
    uint32 shift = static_cast<uint32>(math::Max(entry.lodBias, 0));
    while (shift > 0 && (vertices >> shift) < 2) {
        --shift;
    }

    const double scale = 1.0 / static_cast<double>(1u << shift);
    const double stride = vertices * scale;
    const Vec4& uv = entry.heightmapScaleBias;
    out[GlobalDistanceFieldTerrainTexels] = TerrainFieldFloat4(
        math::Round(static_cast<double>(uv.z) * entry.heightmapSize.x) * scale,
        math::Round(static_cast<double>(uv.w) * entry.heightmapSize.y) * scale, stride, stride);
    out[GlobalDistanceFieldTerrainQuads] = TerrainFieldFloat4(
        (stride - 1.0) / entry.subsectionQuads, entry.subsectionQuads, entry.subsections,
        entry.holes.IsNull() ? -1.0 : static_cast<double>(entry.holeChannel));
    out[GlobalDistanceFieldTerrainHoleScaleBias] = ShaderFloat4{
        entry.holeScaleBias.x, entry.holeScaleBias.y, entry.holeScaleBias.z, entry.holeScaleBias.w};

    // 행 벡터 규칙(p · M)이라 축 하나의 식은 행렬의 열이다. 큰 좌표는 여기서 double로 뺀다.
    const Vec3d localCenter = entry.worldToLocal.TransformPoint(center);
    for (int axis = 0; axis < 3; ++axis) {
        const Mat4d& toLocal = entry.worldToLocal;
        const Mat4d& toWorld = entry.localToWorld;
        out[GlobalDistanceFieldTerrainWorldToLocal + static_cast<uint32>(axis)] =
            TerrainFieldFloat4(toLocal.At(0, axis), toLocal.At(1, axis), toLocal.At(2, axis),
                               localCenter[axis]);
        out[GlobalDistanceFieldTerrainLocalToWorld + static_cast<uint32>(axis)] =
            TerrainFieldFloat4(toWorld.At(0, axis), toWorld.At(1, axis), toWorld.At(2, axis),
                               toWorld.At(3, axis) - center[axis]);
    }

    const Vec3d boxCenter = entry.bounds.Center() - center;
    const Vec3d boxExtent = entry.bounds.HalfExtents();
    out[GlobalDistanceFieldTerrainCenter] = TerrainFieldFloat4(
        boxCenter.x, boxCenter.y, boxCenter.z, 1.0 / entry.localToWorld.GetScaledAxis(0).Length());
    out[GlobalDistanceFieldTerrainExtent] = TerrainFieldFloat4(
        boxExtent.x, boxExtent.y, boxExtent.z, 1.0 / entry.localToWorld.GetScaledAxis(1).Length());
    out[GlobalDistanceFieldTerrainHoleOffset] =
        TerrainFieldFloat4(entry.holeOffset.x, entry.holeOffset.y, thickness, 0.0);
    const uint32 uses = (entry.inDistanceField ? GlobalDistanceFieldTerrainInField : 0u) |
                        (entry.hasCard ? GlobalDistanceFieldTerrainHasCard : 0u);
    out[GlobalDistanceFieldTerrainRow] =
        TerrainFieldFloat4(entry.gpuRow & 0xFFFFu, entry.gpuRow >> 16u, uses, 0.0);
}

GlobalFieldTerrainDistance DistanceToGlobalFieldTerrain(const ShaderFloat4* row,
                                                        const GlobalFieldTerrainImages& images,
                                                        double voxel,
                                                        const Vec3d& position) noexcept {
    const TerrainFieldReader reader(row, images);
    const ShaderFloat4* toLocal = row + GlobalDistanceFieldTerrainWorldToLocal;
    const ShaderFloat4* toWorld = row + GlobalDistanceFieldTerrainLocalToWorld;
    const double side = reader.Side();
    const double x = TerrainFieldDot(toLocal[0], position) + toLocal[0].w;
    const double y = TerrainFieldDot(toLocal[1], position) + toLocal[1].w;
    GlobalFieldTerrainDistance out;
    if (x < 0.0 || y < 0.0 || x > side || y > side || reader.IsHole(x, y)) {
        return out;
    }

    const Vec3d origin(toWorld[0].w, toWorld[1].w, toWorld[2].w);
    const Vec3d surface = origin + reader.Vector(Vec3d(x, y, reader.Height(x, y)));
    const double reachX = voxel * row[GlobalDistanceFieldTerrainCenter].w;
    const double reachY = voxel * row[GlobalDistanceFieldTerrainExtent].w;
    const double left = math::Max(x - reachX, 0.0);
    const double right = math::Min(x + reachX, side);
    const double back = math::Max(y - reachY, 0.0);
    const double front = math::Min(y + reachY, side);
    const Vec3d alongX =
        reader.Vector(Vec3d(right - left, 0.0, reader.Height(right, y) - reader.Height(left, y)));
    const Vec3d alongY =
        reader.Vector(Vec3d(0.0, front - back, reader.Height(x, front) - reader.Height(x, back)));
    Vec3d normal = Cross(alongX, alongY);
    normal = normal * ((Dot(normal, reader.Vector(Vec3d(0.0, 0.0, 1.0))) < 0.0 ? -1.0 : 1.0) /
                       normal.Length());
    const double thickness = row[GlobalDistanceFieldTerrainHoleOffset].z;
    const double distance = Dot(normal, position - surface);
    out.distance = distance < -thickness ? -thickness - distance : distance;
    out.found = true;
    return out;
}

} // namespace rocks::render
