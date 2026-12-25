#include <Renderer/VoxelConeTracing.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VoxelPageCounts.h>

// VoxelConeTracing 설정과 sparse brick clipmap이다(Docs/Design/Renderer 36.2절 VC1).
namespace rocks::render {

namespace {

constexpr uint32 VoxelMinPagesPerAxis = 2;
constexpr uint32 VoxelMaxPagesPerAxis = 32;
constexpr uint32 VoxelMaxIntegrationMode = 2;
constexpr uint32 VoxelMaxBounces = 3;
constexpr uint32 VoxelSmallBrickPool = 128;
constexpr uint32 VoxelLargeBrickPool = 256;

int32 VoxelFloorDiv(double value, double size) noexcept {
    return static_cast<int32>(platform::PlatformMath::Floor(value / size));
}

// 음수도 [0, n)으로 가는 나머지다.
int32 VoxelWrap(int32 value, int32 n) noexcept {
    const int32 r = value % n;
    return r < 0 ? r + n : r;
}

int32 VoxelChebyshev(const IntVec3& a, const IntVec3& b) noexcept {
    return math::Max(math::Abs(a.x - b.x), math::Max(math::Abs(a.y - b.y), math::Abs(a.z - b.z)));
}

bool VoxelFinitePositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

} // namespace

const char* ValidateVoxelConeTracingSettings(const VoxelConeTracingSettings& settings) noexcept {
    if (settings.levels == 0 || settings.levels > VoxelMaxLevels) {
        return "voxel clipmap levels must be 1 to 8";
    }

    if (settings.pagesPerAxis < VoxelMinPagesPerAxis ||
        settings.pagesPerAxis > VoxelMaxPagesPerAxis || settings.pagesPerAxis % 2 != 0) {
        return "voxel clipmap pages per axis must be an even number from 2 to 32";
    }

    if (settings.brickPoolResolution != VoxelSmallBrickPool &&
        settings.brickPoolResolution != VoxelLargeBrickPool) {
        return "voxel brick pool resolution must be 128 or 256";
    }

    if (!VoxelFinitePositive(settings.minVoxelSize) ||
        !VoxelFinitePositive(settings.coneMaxLength)) {
        return "voxel size and cone length must be positive and finite";
    }

    if (settings.integrationMode > VoxelMaxIntegrationMode || settings.bounces > VoxelMaxBounces) {
        return "voxel integration mode must be 0 to 2 and bounces 0 to 3";
    }

    return nullptr;
}

uint32 VoxelBrickCapacity(const VoxelConeTracingSettings& settings) noexcept {
    const uint32 perAxis = settings.brickPoolResolution / VoxelBrickSize;
    return perAxis * perAxis * perAxis;
}

uint32 VoxelDynamicFirstBrick(const VoxelConeTracingSettings& settings) noexcept {
    const uint32 capacity = VoxelBrickCapacity(settings);
    return capacity - capacity / VoxelDynamicBrickDivisor;
}

double VoxelSizeOfLevel(const VoxelConeTracingSettings& settings, uint32 level) noexcept {
    return static_cast<double>(settings.minVoxelSize) * static_cast<double>(1u << level);
}

double VoxelPageSizeOfLevel(const VoxelConeTracingSettings& settings, uint32 level) noexcept {
    return VoxelSizeOfLevel(settings, level) * static_cast<double>(VoxelBrickSize);
}

IntVec3 VoxelPageOf(const VoxelConeTracingSettings& settings, uint32 level,
                    const Vec3d& position) noexcept {
    const double size = VoxelPageSizeOfLevel(settings, level);
    return IntVec3(VoxelFloorDiv(position.x, size), VoxelFloorDiv(position.y, size),
                   VoxelFloorDiv(position.z, size));
}

VoxelOverlap VoxelTriangleOverlapsBox(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                                      const Vec3d& center, double half, double margin) noexcept {
    const Vec3d v[3] = {a - center, b - center, c - center};
    const Vec3d edges[3] = {v[1] - v[0], v[2] - v[1], v[0] - v[2]};
    VoxelOverlap out;
    bool separated = false;
    // 축 하나: 투영 범위가 r 밖이면 분리, 간격이 여유 안이면 경계 표지다.
    const auto test = [&](const Vec3d& axis, double r) noexcept {
        // 영벡터 축(축에 나란한 모서리)은 가르지 못한다(셰이더도 투영이 모두 0이라 분리되지
        // 않는다).
        if (axis.LengthSquared() == 0.0) {
            return;
        }

        const double p0 = Dot(axis, v[0]);
        const double p1 = Dot(axis, v[1]);
        const double p2 = Dot(axis, v[2]);
        const double low = math::Min(p0, math::Min(p1, p2));
        const double high = math::Max(p0, math::Max(p1, p2));
        const double gap = math::Max(low - r, -r - high);
        out.ambiguous = out.ambiguous || math::Abs(gap) <= margin * (1.0 + r);
        separated = separated || gap > 0.0;
    };
    for (const Vec3d& edge : edges) {
        const Vec3d axes[3] = {Vec3d(0.0, -edge.z, edge.y), Vec3d(edge.z, 0.0, -edge.x),
                               Vec3d(-edge.y, edge.x, 0.0)};
        for (const Vec3d& axis : axes) {
            test(axis, half * (math::Abs(axis.x) + math::Abs(axis.y) + math::Abs(axis.z)));
        }
    }

    test(Vec3d(1.0, 0.0, 0.0), half);
    test(Vec3d(0.0, 1.0, 0.0), half);
    test(Vec3d(0.0, 0.0, 1.0), half);
    const Vec3d normal = Cross(edges[0], edges[1]);
    const double r = half * (math::Abs(normal.x) + math::Abs(normal.y) + math::Abs(normal.z));
    const double distance = math::Abs(Dot(normal, v[0]));
    out.ambiguous = out.ambiguous || math::Abs(distance - r) <= margin * (1.0 + r);
    separated = separated || distance > r;
    out.overlaps = !separated;
    return out;
}

bool ComputeVoxelizeReference(Span<const Vec3d> triangles, double margin, Span<uint8> opacity,
                              Span<uint8> ambiguous) noexcept {
    constexpr usize voxels = static_cast<usize>(VoxelBrickSize) * VoxelBrickSize * VoxelBrickSize;
    if (triangles.Size() % 3 != 0 || opacity.Size() != voxels || ambiguous.Size() != voxels) {
        return false;
    }

    for (usize index = 0; index < voxels; ++index) {
        opacity[index] = 0;
        ambiguous[index] = 0;
    }

    constexpr double half = 0.5;
    for (usize first = 0; first < triangles.Size(); first += 3) {
        const Vec3d& a = triangles[first];
        const Vec3d& b = triangles[first + 1];
        const Vec3d& c = triangles[first + 2];
        // 셰이더처럼 AABB 안만 본다(밖 voxel은 면 축으로 분리된다 — 경계는 그 축 표지가 잡는다).
        const double limit = static_cast<double>(VoxelBrickSize - 1);
        int32 lo[3];
        int32 hi[3];
        for (int axis = 0; axis < 3; ++axis) {
            const double low = math::Min(a[axis], math::Min(b[axis], c[axis]));
            const double high = math::Max(a[axis], math::Max(b[axis], c[axis]));
            lo[axis] = static_cast<int32>(math::Max(platform::PlatformMath::Floor(low) - 1.0, 0.0));
            hi[axis] =
                static_cast<int32>(math::Min(platform::PlatformMath::Floor(high) + 1.0, limit));
        }

        for (int32 z = lo[2]; z <= hi[2]; ++z) {
            for (int32 y = lo[1]; y <= hi[1]; ++y) {
                for (int32 x = lo[0]; x <= hi[0]; ++x) {
                    const Vec3d center(x + half, y + half, z + half);
                    const VoxelOverlap overlap =
                        VoxelTriangleOverlapsBox(a, b, c, center, half, margin);
                    const usize index =
                        (static_cast<usize>(z) * VoxelBrickSize + static_cast<usize>(y)) *
                            VoxelBrickSize +
                        static_cast<usize>(x);
                    opacity[index] = overlap.overlaps ? 1u : opacity[index];
                    ambiguous[index] = overlap.ambiguous ? 1u : ambiguous[index];
                }
            }
        }
    }

    return true;
}

VoxelLocalToVoxel ComputeVoxelLocalToVoxel(const VoxelConeTracingSettings& settings, uint32 level,
                                           const IntVec3& page,
                                           const Mat4d& localToWorld) noexcept {
    // world 점 = 원점 이동 + local 축 셋의 선형 결합이다(행렬 규약과 무관하게 변환으로 얻는다).
    const double voxel = VoxelSizeOfLevel(settings, level);
    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    const Vec3d origin = localToWorld.TransformPoint(Vec3d(0.0, 0.0, 0.0));
    const Vec3d axes[3] = {localToWorld.TransformVector(Vec3d(1.0, 0.0, 0.0)),
                           localToWorld.TransformVector(Vec3d(0.0, 1.0, 0.0)),
                           localToWorld.TransformVector(Vec3d(0.0, 0.0, 1.0))};
    const double pageMin[3] = {static_cast<double>(page.x) * pageSize,
                               static_cast<double>(page.y) * pageSize,
                               static_cast<double>(page.z) * pageSize};
    const auto component = [](const Vec3d& value, int axis) noexcept {
        return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
    };
    VoxelLocalToVoxel result;
    for (int row = 0; row < 3; ++row) {
        result.rows[row] =
            Vec4d(component(axes[0], row) / voxel, component(axes[1], row) / voxel,
                  component(axes[2], row) / voxel, (component(origin, row) - pageMin[row]) / voxel);
    }

    return result;
}

IntVec3 VoxelBrickOrigin(const VoxelConeTracingSettings& settings, uint32 brick) noexcept {
    const uint32 perAxis = settings.brickPoolResolution / VoxelBrickSize;
    return IntVec3(static_cast<int32>((brick % perAxis) * VoxelBrickSize),
                   static_cast<int32>(((brick / perAxis) % perAxis) * VoxelBrickSize),
                   static_cast<int32>((brick / (perAxis * perAxis)) * VoxelBrickSize));
}

bool SameVoxelClipmapLayout(const VoxelConeTracingSettings& a,
                            const VoxelConeTracingSettings& b) noexcept {
    return a.minVoxelSize == b.minVoxelSize && a.levels == b.levels &&
           a.pagesPerAxis == b.pagesPerAxis && a.brickPoolResolution == b.brickPoolResolution;
}

Mat4d VoxelSliceTranslatedWorldToClip(const VoxelConeTracingSettings& settings, uint32 level,
                                      const IntVec3& page, uint32 axis, uint32 slice,
                                      const Vec3d& translatedOrigin) noexcept {
    const double voxel = VoxelSizeOfLevel(settings, level);
    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    // brick voxel 좌표 q = (translated + 원점 − 페이지 최소) / voxel 크기다.
    const double offset[3] = {(translatedOrigin.x - page.x * pageSize) / voxel,
                              (translatedOrigin.y - page.y * pageSize) / voxel,
                              (translatedOrigin.z - page.z * pageSize) / voxel};
    // (u, v, w) 축 번호다.
    const int32 u = static_cast<int32>((axis + 1) % VoxelMaterialAxisCount);
    const int32 v = static_cast<int32>((axis + 2) % VoxelMaterialAxisCount);
    const int32 w = static_cast<int32>(axis % VoxelMaterialAxisCount);
    const double half = static_cast<double>(VoxelBrickSize) * 0.5;
    Mat4d result;
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            result.At(row, column) = 0.0;
        }
    }

    result.At(u, 0) = 1.0 / (half * voxel);
    result.At(3, 0) = offset[u] / half - 1.0;
    result.At(v, 1) = -1.0 / (half * voxel);
    result.At(3, 1) = 1.0 - offset[v] / half;
    result.At(w, 2) = 1.0 / voxel;
    result.At(3, 2) = offset[w] - static_cast<double>(slice);
    result.At(3, 3) = 1.0;
    return result;
}

void VoxelConeDirections(const Vec3d& normal, Vec3d (&directions)[VoxelConeCount],
                         double (&weights)[VoxelConeCount], double rotation) noexcept {
    // Duff 2017 branchless ONB(셰이더와 같은 식)다.
    const double sign = normal.z >= 0.0 ? 1.0 : -1.0;
    const double a = -1.0 / (sign + normal.z);
    const double b = normal.x * normal.y * a;
    const Vec3d tangent(1.0 + sign * normal.x * normal.x * a, sign * b, -sign * normal.x);
    const Vec3d bitangent(b, sign + normal.y * normal.y * a, -normal.y);
    const double tilt = VoxelConeRingTiltDegrees * math::Pi<double> / 180.0;
    const double cosTilt = platform::PlatformMath::Cos(tilt);
    const double sinTilt = platform::PlatformMath::Sin(tilt);
    directions[0] = normal;
    weights[0] = 1.0;
    for (uint32 ring = 1; ring < VoxelConeCount; ++ring) {
        const double azimuth = 2.0 * math::Pi<double> * static_cast<double>(ring - 1) /
                                   static_cast<double>(VoxelConeCount - 1) +
                               rotation;
        const Vec3d around = tangent * platform::PlatformMath::Cos(azimuth) +
                             bitangent * platform::PlatformMath::Sin(azimuth);
        directions[ring] = normal * cosTilt + around * sinTilt;
        weights[ring] = cosTilt;
    }
}

namespace {

// radiance atlas(RGBA16Float) 한 texel의 rgb다.
Vec3d VoxelRadianceAt(Span<const uint8> radiance, usize texel) noexcept {
    double channels[3];
    for (int channel = 0; channel < 3; ++channel) {
        const usize at = texel * 8 + static_cast<usize>(channel) * 2;
        channels[channel] =
            Float16{static_cast<uint16>(radiance[at] | (radiance[at + 1] << 8))}.ToFloat();
    }

    return Vec3d(channels[0], channels[1], channels[2]);
}

} // namespace

double SampleVoxelOpacity(const VoxelOpacitySource& source, uint32 level,
                          const Vec3d& position) noexcept {
    Vec3d color;
    return SampleVoxelOpacityColor(source, Span<const uint8>(), level, position, color);
}

double SampleVoxelOpacityColor(const VoxelOpacitySource& source, Span<const uint8> radiance,
                               uint32 level, const Vec3d& position, Vec3d& color) noexcept {
    color = Vec3d(0.0, 0.0, 0.0);
    const VoxelConeTracingSettings& settings = source.settings;
    if (level >= settings.levels || level >= source.windowOrigins.Size()) {
        return -1.0;
    }

    const double voxel = VoxelSizeOfLevel(settings, level);
    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    const IntVec3& origin = source.windowOrigins[level];
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    const double extent = static_cast<double>(pages * static_cast<int32>(VoxelBrickSize)) - 1.0;
    // 창 최소 모서리 기준 voxel 좌표(voxel 중심이 정수)다.
    const double v[3] = {(position.x - origin.x * pageSize) / voxel - 0.5,
                         (position.y - origin.y * pageSize) / voxel - 0.5,
                         (position.z - origin.z * pageSize) / voxel - 0.5};
    for (const double component : v) {
        if (!(component >= 0.0 && component <= extent)) {
            return -1.0;
        }
    }

    const int32 base[3] = {static_cast<int32>(platform::PlatformMath::Floor(v[0])),
                           static_cast<int32>(platform::PlatformMath::Floor(v[1])),
                           static_cast<int32>(platform::PlatformMath::Floor(v[2]))};
    const double fraction[3] = {v[0] - base[0], v[1] - base[1], v[2] - base[2]};
    const int32 originMod[3] = {VoxelWrap(origin.x, pages), VoxelWrap(origin.y, pages),
                                VoxelWrap(origin.z, pages)};
    const int32 brickSize = static_cast<int32>(VoxelBrickSize);
    const int32 limit = static_cast<int32>(extent);
    double result = 0.0;
    bool layered = false;
    for (int32 corner = 0; corner < 8; ++corner) {
        int32 c[3];
        double weight = 1.0;
        for (int32 axis = 0; axis < 3; ++axis) {
            const int32 bit = (corner >> axis) & 1;
            c[axis] = math::Min(base[axis] + bit, limit);
            weight *= bit != 0 ? fraction[axis] : 1.0 - fraction[axis];
        }

        if (weight == 0.0) {
            continue;
        }

        int32 slot[3];
        for (int32 axis = 0; axis < 3; ++axis) {
            slot[axis] = (originMod[axis] + c[axis] / brickSize) % pages;
        }

        const usize texel =
            ((static_cast<usize>(level) * pages + slot[2]) * pages + slot[1]) * pages + slot[0];
        if (texel >= source.pageTable.Size()) {
            return -1.0;
        }

        // 두 층(정적·동적 — 36.6c절 BW5c)을 더한다.
        const uint32 entry = source.pageTable[texel];
        const uint32 layerBricks[2] = {VoxelStaticBrickOf(entry), VoxelDynamicBrickOf(entry)};
        for (uint32 layer = 0; layer < 2; ++layer) {
            const uint32 brick = layerBricks[layer];
            if (brick == VoxelNoBrick) {
                continue;
            }

            layered = layered || layer == 1;
            const IntVec3 brickOrigin = VoxelBrickOrigin(settings, brick);
            const usize resolution = settings.brickPoolResolution;
            const usize offset =
                ((static_cast<usize>(brickOrigin.z + c[2] % brickSize) * resolution +
                  static_cast<usize>(brickOrigin.y + c[1] % brickSize)) *
                     resolution +
                 static_cast<usize>(brickOrigin.x + c[0] % brickSize)) *
                4;
            if (offset >= source.atlas.Size()) {
                return -1.0;
            }

            result += weight * static_cast<double>(source.atlas[offset]) / 255.0;
            if (offset * 2 + 8 <= radiance.Size()) {
                color = color + VoxelRadianceAt(radiance, offset / 4) * weight;
            }
        }
    }

    // 동적 층을 읽은 표본만 합이 1을 넘으면 정규화한다(겹친 칸이 두 배가 되지 않는다).
    if (layered && result > 1.0) {
        color = color * (1.0 / result);
        result = 1.0;
    }

    return result;
}

namespace {

// 단계 level의 world voxel 칸(정수)의 무방향 opacity·radiance다(두 층 합 — 동적 층이 있고 1을
// 넘으면 정규화, 표본과 같은 규칙). 창 밖이면 0이다.
double VoxelTexelOpacityColor(const VoxelOpacitySource& source, Span<const uint8> radiance,
                              uint32 level, const IntVec3& voxel, Vec3d& color) noexcept {
    color = Vec3d(0.0, 0.0, 0.0);
    const VoxelConeTracingSettings& settings = source.settings;
    const int32 brickSize = static_cast<int32>(VoxelBrickSize);
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    const IntVec3& origin = source.windowOrigins[level];
    const int32 v[3] = {voxel.x, voxel.y, voxel.z};
    const int32 o[3] = {origin.x, origin.y, origin.z};
    int32 page[3];
    int32 cell[3];
    for (int32 axis = 0; axis < 3; ++axis) {
        page[axis] = v[axis] >= 0 ? v[axis] / brickSize : -((-v[axis] + brickSize - 1) / brickSize);
        cell[axis] = v[axis] - page[axis] * brickSize;
        if (page[axis] < o[axis] || page[axis] >= o[axis] + pages) {
            return 0.0;
        }
    }

    const usize slot = ((static_cast<usize>(level) * pages + VoxelWrap(page[2], pages)) * pages +
                        VoxelWrap(page[1], pages)) *
                           pages +
                       VoxelWrap(page[0], pages);
    if (slot >= source.pageTable.Size()) {
        return 0.0;
    }

    const uint32 entry = source.pageTable[slot];
    const uint32 layerBricks[2] = {VoxelStaticBrickOf(entry), VoxelDynamicBrickOf(entry)};
    const usize resolution = settings.brickPoolResolution;
    double opacity = 0.0;
    bool layered = false;
    for (uint32 layer = 0; layer < 2; ++layer) {
        const uint32 brick = layerBricks[layer];
        if (brick == VoxelNoBrick) {
            continue;
        }

        layered = layered || layer == 1;
        const IntVec3 brickOrigin = VoxelBrickOrigin(settings, brick);
        const usize texel = (static_cast<usize>(brickOrigin.z + cell[2]) * resolution +
                             static_cast<usize>(brickOrigin.y + cell[1])) *
                                resolution +
                            static_cast<usize>(brickOrigin.x + cell[0]);
        if (texel * 4 >= source.atlas.Size()) {
            continue;
        }

        opacity += static_cast<double>(source.atlas[texel * 4]) / 255.0;
        if (texel * 8 + 8 <= radiance.Size()) {
            color = color + VoxelRadianceAt(radiance, texel);
        }
    }

    if (layered && opacity > 1.0) {
        color = color * (1.0 / opacity);
        opacity = 1.0;
    }

    return opacity;
}

} // namespace

uint32 VoxelDirectionalRegionSize(const VoxelConeTracingSettings& settings) noexcept {
    return settings.pagesPerAxis * VoxelDirectionalVoxelsPerPage;
}

usize VoxelDirectionalTexelCount(const VoxelConeTracingSettings& settings) noexcept {
    const usize size = VoxelDirectionalRegionSize(settings);
    return settings.levels < 2
               ? 0u
               : size * size * size * VoxelDirectionalFaceCount * (settings.levels - 1);
}

IntVec3 VoxelDirectionalRegionOrigin(Span<const IntVec3> windowOrigins, uint32 level) noexcept {
    if (level == 0 || level > windowOrigins.Size()) {
        return IntVec3(0, 0, 0);
    }

    const IntVec3& finer = windowOrigins[level - 1];
    const int32 scale = static_cast<int32>(VoxelDirectionalVoxelsPerPage);
    return IntVec3(finer.x * scale, finer.y * scale, finer.z * scale);
}

usize VoxelDirectionalIndex(const VoxelConeTracingSettings& settings, uint32 level, uint32 face,
                            const IntVec3& voxel) noexcept {
    const usize size = VoxelDirectionalRegionSize(settings);
    return (((static_cast<usize>(level) - 1) * VoxelDirectionalFaceCount + face) * size +
            static_cast<usize>(voxel.z)) *
               size * size +
           static_cast<usize>(voxel.y) * size + static_cast<usize>(voxel.x);
}

bool BuildVoxelDirectionalReference(const VoxelOpacitySource& source, Span<const uint8> radiance,
                                    Span<float> out) noexcept {
    const VoxelConeTracingSettings& settings = source.settings;
    if (out.Size() != VoxelDirectionalTexelCount(settings) * 4 ||
        source.windowOrigins.Size() < settings.levels) {
        return false;
    }

    const int32 size = static_cast<int32>(VoxelDirectionalRegionSize(settings));
    for (uint32 level = 1; level < settings.levels; ++level) {
        const IntVec3 origin = VoxelDirectionalRegionOrigin(source.windowOrigins, level);
        const IntVec3 childOrigin = VoxelDirectionalRegionOrigin(source.windowOrigins, level - 1);
        for (int32 z = 0; z < size; ++z) {
            for (int32 y = 0; y < size; ++y) {
                for (int32 x = 0; x < size; ++x) {
                    // 자식 2³의 (radiance, opacity)다. 아래 단계 축소 영역 안이면 면마다 다르다.
                    for (uint32 face = 0; face < VoxelDirectionalFaceCount; ++face) {
                        const uint32 axis = face / 2;
                        const bool positive = (face & 1u) == 0;
                        Vec3d sum(0.0, 0.0, 0.0);
                        double alphaSum = 0.0;
                        for (int32 across = 0; across < 4; ++across) {
                            Vec3d c[2];
                            double a[2];
                            for (int32 along = 0; along < 2; ++along) {
                                // 앞(진행 방향으로 먼저 만나는 자식)이 along 0이다.
                                const int32 step = positive ? along : 1 - along;
                                int32 offset[3];
                                offset[axis] = step;
                                offset[(axis + 1) % 3] = across & 1;
                                offset[(axis + 2) % 3] = across >> 1;
                                const IntVec3 child(2 * (origin.x + x) + offset[0],
                                                    2 * (origin.y + y) + offset[1],
                                                    2 * (origin.z + z) + offset[2]);
                                const IntVec3 local(child.x - childOrigin.x,
                                                    child.y - childOrigin.y,
                                                    child.z - childOrigin.z);
                                const bool inChildRegion =
                                    level >= 2 && local.x >= 0 && local.y >= 0 && local.z >= 0 &&
                                    local.x < size && local.y < size && local.z < size;
                                if (inChildRegion) {
                                    const usize at =
                                        VoxelDirectionalIndex(settings, level - 1, face, local) * 4;
                                    c[along] = Vec3d(out[at], out[at + 1], out[at + 2]);
                                    a[along] = out[at + 3];
                                } else {
                                    a[along] = VoxelTexelOpacityColor(source, radiance, level - 1,
                                                                      child, c[along]);
                                }
                            }

                            sum = sum + c[0] + c[1] * (1.0 - a[0]);
                            alphaSum += a[0] + (1.0 - a[0]) * a[1];
                        }

                        const usize at =
                            VoxelDirectionalIndex(settings, level, face, IntVec3(x, y, z)) * 4;
                        out[at] = static_cast<float>(sum.x * 0.25);
                        out[at + 1] = static_cast<float>(sum.y * 0.25);
                        out[at + 2] = static_cast<float>(sum.z * 0.25);
                        out[at + 3] = static_cast<float>(alphaSum * 0.25);
                    }
                }
            }
        }
    }

    return true;
}

double SampleVoxelDirectionalColor(const VoxelOpacitySource& source, uint32 level,
                                   const Vec3d& position, const Vec3d& direction,
                                   Vec3d& color) noexcept {
    color = Vec3d(0.0, 0.0, 0.0);
    const VoxelConeTracingSettings& settings = source.settings;
    if (level == 0 || level >= settings.levels ||
        source.directional.Size() != VoxelDirectionalTexelCount(settings) * 4) {
        return -1.0;
    }

    const double voxel = VoxelSizeOfLevel(settings, level);
    const IntVec3 origin = VoxelDirectionalRegionOrigin(source.windowOrigins, level);
    const int32 size = static_cast<int32>(VoxelDirectionalRegionSize(settings));
    const double u[3] = {position.x / voxel - 0.5 - origin.x, position.y / voxel - 0.5 - origin.y,
                         position.z / voxel - 0.5 - origin.z};
    for (const double component : u) {
        if (!(component >= 0.0 && component <= static_cast<double>(size - 1))) {
            return -1.0;
        }
    }

    const double d[3] = {direction.x, direction.y, direction.z};
    const double total = math::Abs(d[0]) + math::Abs(d[1]) + math::Abs(d[2]);
    if (!(total > 0.0)) {
        return -1.0;
    }

    int32 base[3];
    double fraction[3];
    for (int32 axis = 0; axis < 3; ++axis) {
        base[axis] = static_cast<int32>(platform::PlatformMath::Floor(u[axis]));
        fraction[axis] = u[axis] - base[axis];
    }

    double opacity = 0.0;
    for (int32 axis = 0; axis < 3; ++axis) {
        const double share = math::Abs(d[axis]) / total;
        if (share == 0.0) {
            continue;
        }

        const uint32 face = static_cast<uint32>(axis) * 2 + (d[axis] >= 0.0 ? 0u : 1u);
        for (int32 corner = 0; corner < 8; ++corner) {
            int32 c[3];
            double weight = share;
            for (int32 k = 0; k < 3; ++k) {
                const int32 bit = (corner >> k) & 1;
                c[k] = math::Min(base[k] + bit, size - 1);
                weight *= bit != 0 ? fraction[k] : 1.0 - fraction[k];
            }

            if (weight == 0.0) {
                continue;
            }

            const usize at =
                VoxelDirectionalIndex(settings, level, face, IntVec3(c[0], c[1], c[2])) * 4;
            color = color + Vec3d(source.directional[at], source.directional[at + 1],
                                  source.directional[at + 2]) *
                                weight;
            opacity += weight * source.directional[at + 3];
        }
    }

    return opacity;
}

double TraceVoxelCone(const VoxelOpacitySource& source, const Vec3d& origin,
                      const Vec3d& direction) noexcept {
    Vec3d light;
    return TraceVoxelConeLight(source, Span<const uint8>(), origin, direction, light);
}

double TraceVoxelConeLight(const VoxelOpacitySource& source, Span<const uint8> radiance,
                           const Vec3d& origin, const Vec3d& direction, Vec3d& light) noexcept {
    double coneAlpha = 0.0;
    return TraceVoxelConeApertureLight(source, radiance, origin, direction, VoxelConeHalfAngleTan,
                                       light, coneAlpha);
}

double VoxelSpecularHalfAngleTan(double roughness) noexcept {
    const double clamped = math::Min(math::Max(roughness, 0.0), 1.0);
    const double exponent = platform::PlatformMath::Pow(2.0, 10.0 * (1.0 - clamped) + 1.0);
    const double angle =
        platform::PlatformMath::Acos(platform::PlatformMath::Pow(0.5, 1.0 / exponent));
    return platform::PlatformMath::Tan(angle);
}

double TraceVoxelSpecular(const VoxelOpacitySource& source, Span<const uint8> radiance,
                          const Vec3d& position, const Vec3d& normal, const Vec3d& viewOrigin,
                          double roughness, Vec3d& light) noexcept {
    const Vec3d toView = viewOrigin - position;
    const double length = toView.Length();
    const Vec3d view = length > 0.0 ? toView * (1.0 / length) : normal;
    const Vec3d reflected = normal * (2.0 * Dot(view, normal)) - view;
    double coneAlpha = 0.0;
    (void)TraceVoxelConeApertureLight(
        source, radiance, position + normal * static_cast<double>(source.settings.minVoxelSize),
        reflected, VoxelSpecularHalfAngleTan(roughness), light, coneAlpha);
    light = light * static_cast<double>(source.settings.specularAmplifier);
    return coneAlpha;
}

double TraceVoxelConeApertureLight(const VoxelOpacitySource& source, Span<const uint8> radiance,
                                   const Vec3d& origin, const Vec3d& direction, double halfAngleTan,
                                   Vec3d& light, double& coneAlpha) noexcept {
    light = Vec3d(0.0, 0.0, 0.0);
    coneAlpha = 0.0;
    const VoxelConeTracingSettings& settings = source.settings;
    const double v0 = settings.minVoxelSize;
    double t = v0;
    double alpha = 0.0;
    double occlusion = 0.0;
    for (uint32 step = 0; step < VoxelConeMaxSteps; ++step) {
        if (t > settings.coneMaxLength) {
            break;
        }

        const double diameter = math::Max(v0, 2.0 * t * halfAngleTan);
        uint32 level = static_cast<uint32>(math::Max(
            0.0, platform::PlatformMath::Floor(platform::PlatformMath::Log2(diameter / v0))));
        level = math::Min(level, settings.levels - 1);
        const Vec3d position = origin + direction * t;
        double sampled = -1.0;
        Vec3d color;
        for (; level < settings.levels; ++level) {
            // 위 단계의 축소 영역은 방향 값(36.6d절 BW5d), 그 밖은 무방향 표본이다.
            sampled = settings.directional && level >= 1
                          ? SampleVoxelDirectionalColor(source, level, position, direction, color)
                          : -1.0;
            if (sampled < 0.0) {
                sampled = SampleVoxelOpacityColor(source, radiance, level, position, color);
            }

            if (sampled >= 0.0) {
                break;
            }
        }

        if (sampled < 0.0) {
            break;
        }

        const double stride = diameter * 0.5;
        const double corrected =
            1.0 - platform::PlatformMath::Pow(1.0 - math::Min(sampled, 1.0),
                                              stride / VoxelSizeOfLevel(settings, level));
        occlusion += (1.0 - alpha) * corrected / (1.0 + VoxelConeDistanceFalloff * t);
        if (sampled > 0.0) {
            light = light + color * ((1.0 - alpha) * corrected / sampled);
        }

        alpha += (1.0 - alpha) * corrected;
        if (alpha >= VoxelConeOpaqueAlpha) {
            break;
        }

        t += stride;
    }

    coneAlpha = alpha;
    return math::Min(occlusion, 1.0);
}

double TraceVoxelAmbientOcclusion(const VoxelOpacitySource& source, const Vec3d& position,
                                  const Vec3d& normal) noexcept {
    Vec3d irradiance;
    return TraceVoxelIrradiance(source, Span<const uint8>(), position, normal, irradiance);
}

double VoxelTemporalRotation(uint32 frame) noexcept {
    const double turn = 2.0 * math::Pi<double>;
    const double angle = static_cast<double>(frame) * VoxelTemporalGoldenAngle;
    return angle - platform::PlatformMath::Floor(angle / turn) * turn;
}

double VoxelTranslucencySliceOf(double viewDepth) noexcept {
    return platform::PlatformMath::Log2(math::Max(viewDepth, 0.0) * VoxelTranslucencyDepthScale +
                                        1.0) *
           VoxelTranslucencySlicesPerOctave;
}

double VoxelTranslucencySliceDepth(double slice) noexcept {
    return (platform::PlatformMath::Pow(2.0, slice / VoxelTranslucencySlicesPerOctave) - 1.0) /
           VoxelTranslucencyDepthScale;
}

IntVec2 VoxelTranslucencyGridSize(const IntVec2& renderSize) noexcept {
    const int32 pixel = static_cast<int32>(VoxelTranslucencyPixelSize);
    return IntVec2(renderSize.x > 0 ? (renderSize.x + pixel - 1) / pixel : 0,
                   renderSize.y > 0 ? (renderSize.y + pixel - 1) / pixel : 0);
}

Vec3d TraceVoxelTranslucencyIrradiance(const VoxelOpacitySource& source, Span<const uint8> radiance,
                                       const Vec3d& position) noexcept {
    Vec3d gathered(0.0, 0.0, 0.0);
    for (uint32 axis = 0; axis < VoxelConeCount; ++axis) {
        const double sign = (axis & 1u) != 0 ? -1.0 : 1.0;
        const uint32 component = axis >> 1;
        const Vec3d direction(component == 0 ? sign : 0.0, component == 1 ? sign : 0.0,
                              component == 2 ? sign : 0.0);
        Vec3d light;
        (void)TraceVoxelConeLight(source, radiance, position, direction, light);
        gathered = gathered + light;
    }

    return gathered * (math::Pi<double> / static_cast<double>(VoxelConeCount));
}

double TraceVoxelIrradiance(const VoxelOpacitySource& source, Span<const uint8> radiance,
                            const Vec3d& position, const Vec3d& normal, Vec3d& irradiance,
                            double rotation) noexcept {
    Vec3d directions[VoxelConeCount];
    double weights[VoxelConeCount];
    VoxelConeDirections(normal, directions, weights, rotation);
    const Vec3d origin = position + normal * static_cast<double>(source.settings.minVoxelSize);
    double occluded = 0.0;
    double total = 0.0;
    Vec3d gathered(0.0, 0.0, 0.0);
    for (uint32 cone = 0; cone < VoxelConeCount; ++cone) {
        Vec3d light;
        occluded +=
            weights[cone] * TraceVoxelConeLight(source, radiance, origin, directions[cone], light);
        gathered = gathered + light * weights[cone];
        total += weights[cone];
    }

    irradiance = gathered * (math::Pi<double> / total);
    return 1.0 - occluded / total;
}

VoxelInjectLight VoxelInjectLightFrom(const RenderLightDesc& desc,
                                      const Vec3d& lightingColor) noexcept {
    VoxelInjectLight light;
    light.kind = desc.kind == RenderLightKind::Directional ? VoxelInjectKindDirectional
                 : desc.kind == RenderLightKind::Spot      ? VoxelInjectKindSpot
                 : desc.kind == RenderLightKind::Rect      ? VoxelInjectKindRect
                                                           : VoxelInjectKindPoint;
    light.position = desc.position;
    light.direction = desc.direction;
    light.color =
        lightingColor * static_cast<double>(desc.diffuseScale * desc.indirectLightingScale);
    light.invRadius = desc.attenuationRadius > 0.0 ? 1.0 / desc.attenuationRadius : 0.0;
    light.falloffExponent = desc.falloffExponent;
    light.cosOuterCone = desc.cosOuterCone;
    light.invCosConeDifference = desc.invCosConeDifference;
    return light;
}

double VoxelLightVisibility(const VoxelOpacitySource& source, uint32 level, const Vec3d& position,
                            const Vec3d& direction, double distance) noexcept {
    constexpr double StartVoxels = 1.0;
    double voxel = VoxelSizeOfLevel(source.settings, level);
    double t = StartVoxels * voxel;
    double alpha = 0.0;
    for (uint32 step = 0; step < VoxelConeMaxSteps; ++step) {
        if (t > distance) {
            break;
        }

        // 창을 벗어나면 더 넓은 단계에서 같은 점부터 이어 걷는다(36.6a절 BW5a).
        const Vec3d point = position + direction * t;
        double sampled = SampleVoxelOpacity(source, level, point);
        while (sampled < 0.0 && level + 1 < source.settings.levels) {
            ++level;
            voxel = VoxelSizeOfLevel(source.settings, level);
            sampled = SampleVoxelOpacity(source, level, point);
        }

        if (sampled < 0.0) {
            break;
        }

        alpha += (1.0 - alpha) * math::Min(sampled, 1.0);
        if (alpha >= VoxelConeOpaqueAlpha) {
            break;
        }

        t += voxel;
    }

    return 1.0 - alpha;
}

double VoxelSunVisibilityReference(const VoxelSunShadowSource& sun, uint32 level,
                                   const Vec3d& center, const Vec3d& normal, uint32 axis,
                                   double depth, double voxelSize) noexcept {
    constexpr uint32 Axes = 3;
    if (level >= sun.levels.Size() || axis >= Axes || sun.atlasSize == 0 ||
        sun.depth.Size() < static_cast<usize>(sun.atlasSize) * sun.atlasSize) {
        return -1.0;
    }

    const VoxelSunLevel& map = sun.levels[level];
    const double n[Axes] = {normal.x, normal.y, normal.z};
    if (map.resolution == 0 || n[axis] == 0.0) {
        return -1.0;
    }

    // 깊이 축 a의 두 수직 축(slice 투영과 같은 순서)이다.
    const uint32 u = (axis + 1) % Axes;
    const uint32 v = (axis + 2) % Axes;
    const double side = static_cast<double>(VoxelSunSampleSide);
    const double half = (side - 1.0) * 0.5;
    const Vec3d lift = normal * (VoxelSunNormalOffsetTexels * map.texelSize);
    double lit = 0.0;
    uint32 count = 0;
    for (uint32 j = 0; j < VoxelSunSampleSide; ++j) {
        for (uint32 i = 0; i < VoxelSunSampleSide; ++i) {
            const double su = (i - half) / side;
            const double sv = (j - half) / side;
            const double w = depth - 0.5 - (n[u] * su + n[v] * sv) / n[axis];
            if (math::Abs(w) > 0.5) {
                continue;
            }

            double offset[Axes];
            offset[axis] = w;
            offset[u] = su;
            offset[v] = sv;
            const Vec3d point = center + Vec3d(offset[0], offset[1], offset[2]) * voxelSize + lift;
            const Vector4<double> clip =
                Vector4<double>(point.x, point.y, point.z, 1.0) * map.toClip;
            if (math::Abs(clip.x) >= 1.0 || math::Abs(clip.y) >= 1.0 || clip.z < 0.0 ||
                clip.z > 1.0) {
                return -1.0;
            }

            const uint32 x = map.innerX + static_cast<uint32>(
                                              math::Floor((clip.x * 0.5 + 0.5) * map.resolution));
            const uint32 y = map.innerY + static_cast<uint32>(
                                              math::Floor((0.5 - clip.y * 0.5) * map.resolution));
            if (x >= sun.atlasSize || y >= sun.atlasSize) {
                return -1.0;
            }

            lit += clip.z <= sun.depth[static_cast<usize>(y) * sun.atlasSize + x] ? 1.0 : 0.0;
            ++count;
        }
    }

    return count > 0 ? lit / count : -1.0;
}

Vec3d InjectVoxelRadianceReference(const VoxelOpacitySource& source,
                                   const VoxelMaterialSource& material,
                                   Span<const VoxelInjectLight> lights, uint32 level,
                                   const IntVec3& page, uint32 brick, const IntVec3& voxel,
                                   const VoxelSunShadowSource* sun) noexcept {
    const VoxelConeTracingSettings& settings = source.settings;
    const IntVec3 origin = VoxelBrickOrigin(settings, brick);
    const usize resolution = settings.brickPoolResolution;
    const usize texel = (static_cast<usize>(origin.z + voxel.z) * resolution +
                         static_cast<usize>(origin.y + voxel.y)) *
                            resolution +
                        static_cast<usize>(origin.x + voxel.x);
    if (texel * 4 >= source.atlas.Size() || source.atlas[texel * 4] == 0 ||
        texel * 4 >= material.albedo.Size() || texel * 4 >= material.normal.Size() ||
        texel * 8 >= material.emissive.Size()) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    const double voxelSize = VoxelSizeOfLevel(settings, level);
    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    const Vec3d position(page.x * pageSize + (voxel.x + 0.5) * voxelSize,
                         page.y * pageSize + (voxel.y + 0.5) * voxelSize,
                         page.z * pageSize + (voxel.z + 0.5) * voxelSize);
    const uint8* albedoBytes = material.albedo.Data() + texel * 4;
    const Vec3d albedo(albedoBytes[0] / 255.0, albedoBytes[1] / 255.0, albedoBytes[2] / 255.0);
    const uint8* normalBytes = material.normal.Data() + texel * 4;
    const bool directed = normalBytes[3] >= 128;
    Vec3d normal(normalBytes[0] / 255.0 * 2.0 - 1.0, normalBytes[1] / 255.0 * 2.0 - 1.0,
                 normalBytes[2] / 255.0 * 2.0 - 1.0);
    const double normalLength = normal.Length();
    if (normalLength > 0.0) {
        normal = normal * (1.0 / normalLength);
    }

    uint16 halves[4];
    for (int channel = 0; channel < 4; ++channel) {
        halves[channel] =
            static_cast<uint16>(material.emissive[texel * 8 + channel * 2] |
                                (material.emissive[texel * 8 + channel * 2 + 1] << 8));
    }

    // 표면 깊이(albedo a)와 깊이 축(emissive a — 36.6e절 BW5e)이다.
    const double surfaceDepth = albedoBytes[3] / 255.0;
    const double axisValue = Float16{halves[3]}.ToFloat();
    const uint32 surfaceAxis = axisValue >= 0.0 && axisValue < VoxelSurfaceAxisNone
                                   ? static_cast<uint32>(axisValue)
                                   : VoxelSurfaceAxisNone;
    Vec3d irradiance(0.0, 0.0, 0.0);
    for (usize lightIndex = 0; lightIndex < lights.Size(); ++lightIndex) {
        const VoxelInjectLight& light = lights[lightIndex];
        Vec3d toLight = light.direction;
        double distance = settings.coneMaxLength;
        double mask = 1.0;
        if (light.kind != VoxelInjectKindDirectional) {
            const Vec3d offset = light.position - position;
            const double distSqr = offset.LengthSquared();
            distance = platform::PlatformMath::Sqrt(distSqr);
            toLight = distance > 0.0 ? offset * (1.0 / distance) : light.direction;
            const double scaled = distSqr * light.invRadius * light.invRadius;
            if (light.falloffExponent == 0.0) {
                const double window = math::Min(math::Max(1.0 - scaled * scaled, 0.0), 1.0);
                mask = window * window / (distSqr + 1.0);
            } else {
                mask = platform::PlatformMath::Pow(1.0 - math::Min(math::Max(scaled, 0.0), 1.0),
                                                   light.falloffExponent);
            }

            if (light.kind == VoxelInjectKindSpot) {
                const double cone =
                    math::Min(math::Max((Dot(toLight, light.direction) - light.cosOuterCone) *
                                            light.invCosConeDifference,
                                        0.0),
                              1.0);
                mask *= cone * cone;
            }

            if (light.kind == VoxelInjectKindRect && Dot(light.direction, toLight) < 0.0) {
                mask = 0.0;
            }
        }

        const double lambert = directed ? math::Max(Dot(normal, toLight), 0.0)
                                        : VoxelInjectUndirectedLambertPercent / 100.0;
        if (mask * lambert > 0.0) {
            // 태양 그림자 맵(36.6e절 BW5e)이 맡지 못하면(−1) voxel 광선이다.
            double visibility = -1.0;
            if (sun != nullptr && lightIndex == sun->lightIndex &&
                light.kind == VoxelInjectKindDirectional && directed &&
                surfaceAxis != VoxelSurfaceAxisNone) {
                visibility = VoxelSunVisibilityReference(*sun, level, position, normal, surfaceAxis,
                                                         surfaceDepth, voxelSize);
            }

            if (visibility < 0.0) {
                visibility = VoxelLightVisibility(source, level, position, toLight, distance);
            }

            irradiance = irradiance + light.color * (mask * lambert * visibility);
        }
    }

    const Vec3d emissive(Float16{halves[0]}.ToFloat(), Float16{halves[1]}.ToFloat(),
                         Float16{halves[2]}.ToFloat());
    return Vec3d(albedo.x * irradiance.x, albedo.y * irradiance.y, albedo.z * irradiance.z) *
               static_cast<double>(settings.injectionMultiplier) +
           emissive * static_cast<double>(settings.emissiveMultiplier);
}

Vec3d BounceVoxelRadianceReference(const VoxelOpacitySource& source,
                                   const VoxelMaterialSource& material, Span<const uint8> direct,
                                   Span<const uint8> previous, uint32 level, const IntVec3& page,
                                   uint32 brick, const IntVec3& voxel) noexcept {
    const VoxelConeTracingSettings& settings = source.settings;
    const IntVec3 origin = VoxelBrickOrigin(settings, brick);
    const usize resolution = settings.brickPoolResolution;
    const usize texel = (static_cast<usize>(origin.z + voxel.z) * resolution +
                         static_cast<usize>(origin.y + voxel.y)) *
                            resolution +
                        static_cast<usize>(origin.x + voxel.x);
    if (texel * 4 >= source.atlas.Size() || source.atlas[texel * 4] == 0 ||
        texel * 8 + 8 > direct.Size() || texel * 4 + 4 > material.normal.Size() ||
        texel * 4 + 4 > material.albedo.Size()) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    const Vec3d r0 = VoxelRadianceAt(direct, texel);
    const uint8* normalBytes = material.normal.Data() + texel * 4;
    if (normalBytes[3] < 128) {
        return r0;
    }

    Vec3d normal(normalBytes[0] / 255.0 * 2.0 - 1.0, normalBytes[1] / 255.0 * 2.0 - 1.0,
                 normalBytes[2] / 255.0 * 2.0 - 1.0);
    const double length = normal.Length();
    normal = length > 0.0 ? normal * (1.0 / length) : Vec3d(0.0, 0.0, 1.0);
    const double voxelSize = VoxelSizeOfLevel(settings, level);
    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    const Vec3d center(page.x * pageSize + (voxel.x + 0.5) * voxelSize,
                       page.y * pageSize + (voxel.y + 0.5) * voxelSize,
                       page.z * pageSize + (voxel.z + 0.5) * voxelSize);
    const Vec3d position =
        center + normal * (voxelSize - static_cast<double>(settings.minVoxelSize));
    Vec3d irradiance;
    (void)TraceVoxelIrradiance(source, previous, position, normal, irradiance);
    const uint8* albedoBytes = material.albedo.Data() + texel * 4;
    const Vec3d albedo(albedoBytes[0] / 255.0, albedoBytes[1] / 255.0, albedoBytes[2] / 255.0);
    return r0 + Vec3d(albedo.x * irradiance.x, albedo.y * irradiance.y, albedo.z * irradiance.z) *
                    static_cast<double>(settings.injectionMultiplier);
}

IntVec3 VoxelWindowOriginAt(const VoxelConeTracingSettings& settings, uint32 level,
                            const Vec3d& position) noexcept {
    const IntVec3 center = VoxelPageOf(settings, level, position);
    const int32 half = static_cast<int32>(settings.pagesPerAxis) / 2;
    return IntVec3(center.x - half, center.y - half, center.z - half);
}

VoxelClipmap::VoxelClipmap(Allocator& allocator) noexcept
    : pages_(allocator), origins_(allocator), freeBricks_(allocator), occupiedScratch_(allocator) {
}

Result<void> VoxelClipmap::Configure(const VoxelConeTracingSettings& settings) noexcept {
    return Configure(settings, 0, VoxelBrickCapacity(settings));
}

Result<void> VoxelClipmap::Configure(const VoxelConeTracingSettings& settings, uint32 firstBrick,
                                     uint32 brickCount) noexcept {
    if (ValidateVoxelConeTracingSettings(settings) != nullptr ||
        firstBrick > VoxelBrickCapacity(settings) ||
        brickCount > VoxelBrickCapacity(settings) - firstBrick) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize perLevel =
        static_cast<usize>(settings.pagesPerAxis) * settings.pagesPerAxis * settings.pagesPerAxis;
    const usize total = perLevel * settings.levels;
    const uint32 capacity = brickCount;
    if (!pages_.TryResize(total) || !occupiedScratch_.TryResize(total) ||
        !origins_.TryResize(settings.levels) || !freeBricks_.TryResize(capacity)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (Page& page : pages_) {
        page = Page{};
    }

    for (IntVec3& origin : origins_) {
        origin = IntVec3(0, 0, 0);
    }

    // 뒤에서 꺼내므로 낮은 번호가 먼저 나간다.
    for (uint32 index = 0; index < capacity; ++index) {
        freeBricks_[index] = firstBrick + capacity - 1 - index;
    }

    settings_ = settings;
    configured_ = true;
    brickOverflow_ = 0;
    updateSerial_ = 0;
    return Result<void>::Success();
}

usize VoxelClipmap::SlotOf(uint32 level, const IntVec3& page) const noexcept {
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    const usize x = static_cast<usize>(VoxelWrap(page.x, n));
    const usize y = static_cast<usize>(VoxelWrap(page.y, n));
    const usize z = static_cast<usize>(VoxelWrap(page.z, n));
    const usize p = settings_.pagesPerAxis;
    return static_cast<usize>(level) * p * p * p + (z * p + y) * p + x;
}

bool VoxelClipmap::InWindow(uint32 level, const IntVec3& page) const noexcept {
    const IntVec3& origin = origins_[level];
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    return page.x >= origin.x && page.x < origin.x + n && page.y >= origin.y &&
           page.y < origin.y + n && page.z >= origin.z && page.z < origin.z + n;
}

void VoxelClipmap::ReleasePage(Page& page) noexcept {
    page.lastUpdate = 0;
    page.stale = false;
    if (page.brick != VoxelNoBrick) {
        (void)freeBricks_.TryPushBack(page.brick);
        page.brick = VoxelNoBrick;
    }
}

void VoxelClipmap::PageRank(usize slot, uint32& level, int32& distance) const noexcept {
    const usize perLevel = static_cast<usize>(settings_.pagesPerAxis) * settings_.pagesPerAxis *
                           settings_.pagesPerAxis;
    level = static_cast<uint32>(slot / perLevel);
    distance = VoxelChebyshev(pages_[slot].page, VoxelPageOf(settings_, level, camera_));
}

VoxelClipmap::Page* VoxelClipmap::FindBrickDonor(uint64 firstSerial, uint32& level,
                                                 int32& distance) noexcept {
    Page* donor = nullptr;
    for (usize slot = 0; slot < pages_.Size(); ++slot) {
        Page& page = pages_[slot];
        if (page.brick == VoxelNoBrick || page.lastUpdate > firstSerial) {
            continue;
        }

        uint32 pageLevel = 0;
        int32 pageDistance = 0;
        PageRank(slot, pageLevel, pageDistance);
        if (donor == nullptr || pageLevel > level ||
            (pageLevel == level && pageDistance >= distance)) {
            donor = &page;
            level = pageLevel;
            distance = pageDistance;
        }
    }

    return donor;
}

void VoxelClipmap::Update(const Vec3d& camera, Span<const VoxelBounds> occupied) noexcept {
    Update(camera, occupied, {});
}

void VoxelClipmap::Update(const Vec3d& camera, Span<const VoxelBounds> occupied,
                          Span<const uint8> windowPages, Span<const uint32> windowCounts) noexcept {
    changedLevels_ = 0;
    if (!configured_) {
        return;
    }

    camera_ = camera;
    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    const bool hasWindowPages = windowPages.Size() == pages_.Size();
    const bool hasWindowCounts = windowCounts.Size() == pages_.Size();
    usize windowPage = 0;
    for (uint8& value : occupiedScratch_) {
        value = 0;
    }

    for (uint32 level = 0; level < settings_.levels; ++level) {
        const IntVec3 nextOrigin = VoxelWindowOriginAt(settings_, level, camera);
        if (origins_[level] != nextOrigin) {
            changedLevels_ |= 1u << level;
            origins_[level] = nextOrigin;
        }

        const double size = VoxelPageSizeOfLevel(settings_, level);
        const IntVec3& origin = origins_[level];
        for (const VoxelBounds& bounds : occupied) {
            const int32 x0 = math::Max(VoxelFloorDiv(bounds.min.x, size), origin.x);
            const int32 y0 = math::Max(VoxelFloorDiv(bounds.min.y, size), origin.y);
            const int32 z0 = math::Max(VoxelFloorDiv(bounds.min.z, size), origin.z);
            const int32 x1 = math::Min(VoxelFloorDiv(bounds.max.x, size), origin.x + n - 1);
            const int32 y1 = math::Min(VoxelFloorDiv(bounds.max.y, size), origin.y + n - 1);
            const int32 z1 = math::Min(VoxelFloorDiv(bounds.max.z, size), origin.z + n - 1);
            for (int32 z = z0; z <= z1; ++z) {
                for (int32 y = y0; y <= y1; ++y) {
                    for (int32 x = x0; x <= x1; ++x) {
                        occupiedScratch_[SlotOf(level, IntVec3(x, y, z))] = 1;
                    }
                }
            }
        }

        for (int32 z = 0; (hasWindowPages || hasWindowCounts) && z < n; ++z) {
            for (int32 y = 0; y < n; ++y) {
                for (int32 x = 0; x < n; ++x, ++windowPage) {
                    if ((hasWindowPages && windowPages[windowPage] != 0) ||
                        (hasWindowCounts && windowCounts[windowPage] != 0)) {
                        occupiedScratch_[SlotOf(
                            level, IntVec3(origin.x + x, origin.y + y, origin.z + z))] = 1;
                    }
                }
            }
        }

        for (int32 sz = 0; sz < n; ++sz) {
            for (int32 sy = 0; sy < n; ++sy) {
                for (int32 sx = 0; sx < n; ++sx) {
                    // 슬롯이 가리키는 창 안 world 페이지다(toroidal).
                    const IntVec3 world(origin.x + VoxelWrap(sx - origin.x, n),
                                        origin.y + VoxelWrap(sy - origin.y, n),
                                        origin.z + VoxelWrap(sz - origin.z, n));
                    const usize slot = SlotOf(level, world);
                    Page& page = pages_[slot];
                    const bool occupiedNow = occupiedScratch_[slot] != 0;
                    if (!page.live || !(page.page == world)) {
                        // 창을 떠난 페이지는 brick을 돌려주고 새 페이지가 자리를 받는다.
                        ReleasePage(page);
                        page.live = true;
                        page.page = world;
                        page.occupied = occupiedNow;
                        page.dirty = occupiedNow;
                        continue;
                    }

                    if (occupiedNow && !page.occupied) {
                        page.occupied = true;
                        page.dirty = true;
                    } else if (!occupiedNow && page.occupied) {
                        changedLevels_ |= 1u << level;
                        ReleasePage(page);
                        page.occupied = false;
                        page.dirty = false;
                    }
                }
            }
        }
    }
}

void VoxelClipmap::MarkDirty(const Vec3d& min, const Vec3d& max) noexcept {
    MarkDirty(VoxelAllLevels, min, max);
}

void VoxelClipmap::MarkDirty(uint32 levels, const Vec3d& min, const Vec3d& max) noexcept {
    ForEachOccupied(levels, min, max, [](Page& page) noexcept {
        page.dirty = true;
        page.stale = false;
    });
}

void VoxelClipmap::MarkStale(uint32 levels, const Vec3d& min, const Vec3d& max) noexcept {
    ForEachOccupied(levels, min, max, [](Page& page) noexcept { page.stale = !page.dirty; });
}

void VoxelClipmap::MarkPages(Span<const uint8> marks) noexcept {
    if (!configured_ || marks.Size() != pages_.Size()) {
        return;
    }

    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    usize index = 0;
    for (uint32 level = 0; level < settings_.levels; ++level) {
        const IntVec3& origin = origins_[level];
        for (int32 z = 0; z < n; ++z) {
            for (int32 y = 0; y < n; ++y) {
                for (int32 x = 0; x < n; ++x, ++index) {
                    if (marks[index] == 0) {
                        continue;
                    }

                    const IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    if ((marks[index] & VoxelPageMarkDirty) != 0) {
                        MarkPageDirty(level, page);
                    } else {
                        MarkPageStale(level, page);
                    }
                }
            }
        }
    }
}

template <class Mark>
void VoxelClipmap::ForEachOccupied(uint32 levels, const Vec3d& min, const Vec3d& max,
                                   Mark mark) noexcept {
    if (!configured_) {
        return;
    }

    const int32 n = static_cast<int32>(settings_.pagesPerAxis);
    for (uint32 level = 0; level < settings_.levels; ++level) {
        if ((levels & (1u << level)) == 0) {
            continue;
        }

        const double size = VoxelPageSizeOfLevel(settings_, level);
        const IntVec3& origin = origins_[level];
        const int32 x0 = math::Max(VoxelFloorDiv(min.x, size), origin.x);
        const int32 y0 = math::Max(VoxelFloorDiv(min.y, size), origin.y);
        const int32 z0 = math::Max(VoxelFloorDiv(min.z, size), origin.z);
        const int32 x1 = math::Min(VoxelFloorDiv(max.x, size), origin.x + n - 1);
        const int32 y1 = math::Min(VoxelFloorDiv(max.y, size), origin.y + n - 1);
        const int32 z1 = math::Min(VoxelFloorDiv(max.z, size), origin.z + n - 1);
        for (int32 z = z0; z <= z1; ++z) {
            for (int32 y = y0; y <= y1; ++y) {
                for (int32 x = x0; x <= x1; ++x) {
                    Page& page = pages_[SlotOf(level, IntVec3(x, y, z))];
                    if (page.live && page.occupied) {
                        mark(page);
                    }
                }
            }
        }
    }
}

void VoxelClipmap::TakeUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept {
    out.Clear();
    AppendDirtyUpdates(budget, out);
    AppendStaleUpdates(budget - static_cast<uint32>(out.Size()), out);
}

void VoxelClipmap::AppendDirtyUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept {
    AppendUpdates(budget, false, out);
}

void VoxelClipmap::AppendStaleUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept {
    AppendUpdates(budget, true, out);
}

void VoxelClipmap::AppendUpdates(uint32 budget, bool stale, Array<VoxelPageUpdate>& out) noexcept {
    if (!configured_) {
        return;
    }

    // 후보를 (단계, 체비셰프 거리, z, y, x) 순으로 예산만큼 고른다(선택 정렬 — 페이지 수가 작다).
    const uint64 firstSerial = updateSerial_;
    bool overflowed = false;
    for (uint32 taken = 0; taken < budget; ++taken) {
        // free list가 비면 더 뒤 순서의 페이지가 가진 brick을 옮겨 받을 수 있는 후보만 고른다.
        Page* donor = nullptr;
        uint32 donorLevel = 0;
        int32 donorDistance = 0;
        const bool exhausted = freeBricks_.IsEmpty();
        if (exhausted) {
            donor = FindBrickDonor(firstSerial, donorLevel, donorDistance);
        }

        Page* best = nullptr;
        uint32 bestLevel = 0;
        int32 bestDistance = 0;
        for (usize slot = 0; slot < pages_.Size(); ++slot) {
            Page& page = pages_[slot];
            if (!page.live || !page.occupied || !(stale ? page.stale : page.dirty)) {
                continue;
            }

            uint32 level = 0;
            int32 distance = 0;
            PageRank(slot, level, distance);
            if (page.brick == VoxelNoBrick && exhausted &&
                (donor == nullptr || level > donorLevel ||
                 (level == donorLevel && distance >= donorDistance))) {
                overflowed = true;
                continue;
            }

            // 시간 분할 재조명(36.6b절 BW5b)과 stale 페이지는 오래 voxel화하지 않은 것이 먼저다.
            const bool byAge = (settings_.relightBudget != 0 || stale) && best != nullptr &&
                               page.lastUpdate != best->lastUpdate;
            const bool better =
                byAge ? page.lastUpdate < best->lastUpdate
                      : best == nullptr || level < bestLevel ||
                            (level == bestLevel &&
                             (distance < bestDistance ||
                              (distance == bestDistance &&
                               (page.page.z < best->page.z ||
                                (page.page.z == best->page.z &&
                                 (page.page.y < best->page.y ||
                                  (page.page.y == best->page.y && page.page.x < best->page.x)))))));
            if (better) {
                best = &page;
                bestLevel = level;
                bestDistance = distance;
            }
        }

        if (best == nullptr) {
            break;
        }

        // 목록 자리를 먼저 잡는다(실패하면 brick을 옮기지 않는다).
        if (!out.TryPushBack(VoxelPageUpdate{bestLevel, best->page, best->brick})) {
            break;
        }

        if (best->brick == VoxelNoBrick) {
            if (donor != nullptr) {
                ReleasePage(*donor);
                donor->dirty = true;
                changedLevels_ |= 1u << donorLevel;
            }

            best->brick = freeBricks_.TryPopBack().Value();
            out[out.Size() - 1].brick = best->brick;
        }

        best->dirty = false;
        best->stale = false;
        best->lastUpdate = ++updateSerial_;
    }

    brickOverflow_ += overflowed ? 1u : 0u;
}

IntVec3 VoxelClipmap::WindowOrigin(uint32 level) const noexcept {
    return level < origins_.Size() ? origins_[level] : IntVec3(0, 0, 0);
}

uint32 VoxelClipmap::BrickOf(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return VoxelNoBrick;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page ? entry.brick : VoxelNoBrick;
}

bool VoxelClipmap::IsOccupied(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return false;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page && entry.occupied;
}

bool VoxelClipmap::IsDirty(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return false;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page && entry.dirty;
}

bool VoxelClipmap::IsStale(uint32 level, const IntVec3& page) const noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return false;
    }

    const Page& entry = pages_[SlotOf(level, page)];
    return entry.live && entry.page == page && entry.stale;
}

uint32 VoxelClipmap::FreeBrickCount() const noexcept {
    return static_cast<uint32>(freeBricks_.Size());
}

void VoxelClipmap::MarkPageDirty(uint32 level, const IntVec3& page) noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return;
    }

    Page& entry = pages_[SlotOf(level, page)];
    if (entry.live && entry.page == page && entry.occupied) {
        entry.dirty = true;
        entry.stale = false;
    }
}

void VoxelClipmap::MarkPageStale(uint32 level, const IntVec3& page) noexcept {
    if (!configured_ || level >= settings_.levels || !InWindow(level, page)) {
        return;
    }

    Page& entry = pages_[SlotOf(level, page)];
    if (entry.live && entry.page == page && entry.occupied) {
        entry.stale = !entry.dirty;
    }
}

usize VoxelClipmap::PageTableTexelCount() const noexcept {
    return configured_ ? pages_.Size() : 0;
}

bool VoxelClipmap::FillPageTable(Span<uint32> out) const noexcept {
    if (!configured_ || out.Size() != pages_.Size()) {
        return false;
    }

    for (usize slot = 0; slot < pages_.Size(); ++slot) {
        const Page& page = pages_[slot];
        out[slot] = page.live && page.occupied ? page.brick : VoxelNoBrick;
    }

    return true;
}

} // namespace rocks::render
