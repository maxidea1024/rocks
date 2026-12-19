#include <Renderer/HeterogeneousVolumeVoxelGrid.h>

#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <Core/Math/IntersectionContainment.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

using platform::PlatformMath;

constexpr float SqrtThree = 1.7320508075688772f;
// 셰이더 Luminance(Color/ColorSpaces.rsh Rec709LuminanceWeights)와 같은 가중이다.
constexpr float LuminanceR = 0.2126390059f;
constexpr float LuminanceG = 0.7151686788f;
constexpr float LuminanceB = 0.0721923154f;
// 셰이더 HeterogeneousVolumeTransmittanceEpsilon(UE 1e−7)이다.
constexpr float TransmittanceEpsilon = 1.0e-7f;
constexpr uint32 GroupVoxels = HeterogeneousVolumeVoxelGridGroupSize *
                               HeterogeneousVolumeVoxelGridGroupSize *
                               HeterogeneousVolumeVoxelGridGroupSize;

float Luminance(const Vec3& value) noexcept {
    return value.x * LuminanceR + value.y * LuminanceG + value.z * LuminanceB;
}

Vec3 ExpNegative(const Vec3& opticalDepth) noexcept {
    return Vec3(PlatformMath::Exp(-opticalDepth.x), PlatformMath::Exp(-opticalDepth.y),
                PlatformMath::Exp(-opticalDepth.z));
}

bool AllBelow(const Vec3& value, float threshold) noexcept {
    return value.x < threshold && value.y < threshold && value.z < threshold;
}

bool AnyAbove(const Vec3& value, float threshold) noexcept {
    return value.x > threshold || value.y > threshold || value.z > threshold;
}

int32 Component(const IntVec3& value, int axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

// 격자 공간(world − 원점) float 배치다(GPU root 상수와 같은 값).
struct GridFrame {
    Vec3 minimum;
    Vec3 size;
    IntVec3 resolution;
};

GridFrame MakeFrame(const HeterogeneousVolumeVoxelGrid& grid, const Vec3d& origin) noexcept {
    GridFrame frame;
    frame.minimum = Vec3(grid.boundsMin - origin);
    frame.size = Vec3(grid.boundsMax - grid.boundsMin);
    frame.resolution = grid.topResolution;
    return frame;
}

// top 칸 box다(UE CalcVoxelBounds — min + 크기 × (번호 ÷ 해상도)).
void CellBounds(const GridFrame& frame, const IntVec3& cell, Vec3& low, Vec3& high) noexcept {
    const Vec3 resolution(static_cast<float>(frame.resolution.x),
                          static_cast<float>(frame.resolution.y),
                          static_cast<float>(frame.resolution.z));
    const Vec3 index(static_cast<float>(cell.x), static_cast<float>(cell.y),
                     static_cast<float>(cell.z));
    low = frame.minimum + frame.size * (index / resolution);
    high = frame.minimum + frame.size * ((index + Vec3(1.0f, 1.0f, 1.0f)) / resolution);
}

IntVec3 CellOf(uint32 linear, const IntVec3& resolution) noexcept {
    const uint32 x = static_cast<uint32>(resolution.x);
    const uint32 y = static_cast<uint32>(resolution.y);
    return IntVec3(static_cast<int32>(linear % x), static_cast<int32>((linear / x) % y),
                   static_cast<int32>(linear / (x * y)));
}

uint32 LinearOf(const IntVec3& cell, const IntVec3& resolution) noexcept {
    return static_cast<uint32>(cell.x) +
           static_cast<uint32>(resolution.x) *
               (static_cast<uint32>(cell.y) +
                static_cast<uint32>(resolution.y) * static_cast<uint32>(cell.z));
}

// 닫힌 box 겹침이다(UE PrimitiveIntersectsVoxel).
bool BoxesOverlap(const Vec3& aMin, const Vec3& aMax, const Vec3& bMin, const Vec3& bMax) noexcept {
    return !(aMin.x > bMax.x || aMin.y > bMax.y || aMin.z > bMax.z || bMin.x > aMax.x ||
             bMin.y > aMax.y || bMin.z > aMax.z);
}

bool BoxInPlanes(const Vec4 (&planes)[HeterogeneousVolumeVoxelGridFrustumPlaneCount],
                 const Vec3& center, const Vec3& extent) noexcept {
    for (const Vec4& plane : planes) {
        const Vec3 normal(plane.x, plane.y, plane.z);
        const float distance = Dot(center, normal) + plane.w;
        if (distance > Dot(extent, normal.GetAbs())) {
            return false;
        }
    }

    return true;
}

// UE NextPowerOfTwo(int) — 0 이하는 0이다(UE 비트 식과 같은 값).
int32 NextPowerOfTwo(int32 value) noexcept {
    if (value <= 0) {
        return 0;
    }

    uint32 bits = static_cast<uint32>(value) - 1u;
    bits |= bits >> 1;
    bits |= bits >> 2;
    bits |= bits >> 4;
    bits |= bits >> 8;
    bits |= bits >> 16;
    return static_cast<int32>(bits + 1u);
}

Vec3 LoadHalf3(const Array<uint32>& buffer, uint64 voxel) noexcept {
    return UnpackHeterogeneousVolumeGridHalf3(buffer[2 * voxel], buffer[2 * voxel + 1]);
}

void StoreHalf3(Array<uint32>& buffer, uint64 voxel, const Vec3& value) noexcept {
    uint32 packed[2];
    PackHeterogeneousVolumeGridHalf3(value, packed);
    buffer[2 * voxel] = packed[0];
    buffer[2 * voxel + 1] = packed[1];
}

Result<void> ResizeFilled(Array<uint32>& out, uint64 count, uint32 value) noexcept {
    out.Clear();
    if (auto resized = out.TryResize(static_cast<usize>(count)); !resized) {
        return resized;
    }

    for (uint32& element : out) {
        element = value;
    }

    return {};
}

// 묶음 64칸 나무 합이다(셰이더와 같은 순서 — 간격 32, 16, …, 1).
template <typename T>
T TreeSum(T (&values)[GroupVoxels]) noexcept {
    for (uint32 stride = GroupVoxels / 2; stride > 0; stride >>= 1) {
        for (uint32 index = 0; index < stride; ++index) {
            values[index] = values[index] + values[index + stride];
        }
    }

    return values[0];
}

// 래스터 tile 하나의 스레드 값(Morton 번호 자리)이다.
struct TileSamples {
    Vec3 extinction[GroupVoxels];
    Vec3 emission[GroupVoxels];
    Vec3 scattering[GroupVoxels];
};

void SampleTile(const HeterogeneousVolumeGridReferenceVolume& volume, const Vec3d& origin,
                const Mat4d& worldToInstance, float worldVoxelLength, const Vec3& cellLow,
                const Vec3& cellSize, const IntVec3& base, const IntVec3& resolution,
                TileSamples& out) noexcept {
    const RenderHeterogeneousVolumeDesc& desc = volume.item->desc;
    const Vec3 localMin = desc.localBoundsOrigin - desc.localBoundsExtent;
    const Vec3 localMax = desc.localBoundsOrigin + desc.localBoundsExtent;
    for (uint32 thread = 0; thread < GroupVoxels; ++thread) {
        const IntVec3 offset = HeterogeneousVolumeMortonDecode3(thread);
        const IntVec3 voxel(base.x + offset.x, base.y + offset.y, base.z + offset.z);
        Vec3 extinction(0.0f, 0.0f, 0.0f);
        Vec3 emission(0.0f, 0.0f, 0.0f);
        Vec3 scattering(0.0f, 0.0f, 0.0f);
        if (voxel.x < resolution.x && voxel.y < resolution.y && voxel.z < resolution.z) {
            const Vec3 uvw((static_cast<float>(voxel.x) + 0.5f) / static_cast<float>(resolution.x),
                           (static_cast<float>(voxel.y) + 0.5f) / static_cast<float>(resolution.y),
                           (static_cast<float>(voxel.z) + 0.5f) / static_cast<float>(resolution.z));
            const Vec3 grid = uvw * cellSize + cellLow;
            const Vec3 local = Vec3(worldToInstance.TransformPoint(Vec3d(grid) + origin));
            if (local.x >= localMin.x && local.y >= localMin.y && local.z >= localMin.z &&
                local.x <= localMax.x && local.y <= localMax.y && local.z <= localMax.z) {
                const HeterogeneousVolumeReferenceMedium medium =
                    HeterogeneousVolumeClampSample(volume.medium(local, volume.context));
                extinction = medium.extinction / worldVoxelLength * SqrtThree;
                emission = medium.emission / worldVoxelLength * SqrtThree;
                scattering = medium.albedo * extinction;
            }
        }

        out.extinction[thread] = extinction;
        out.emission[thread] = emission;
        out.scattering[thread] = scattering;
    }
}

// 격자 world 점의 bottom voxel 번호다(없으면 거짓 — 셰이더 HeterogeneousVolumeGridVoxel).
bool GridVoxel(const HeterogeneousVolumeVoxelGrid& grid,
               const HeterogeneousVolumeGridReference& reference, const Vec3d& worldPosition,
               uint64& voxel) noexcept {
    if (grid.IsEmpty()) {
        return false;
    }

    const Vec3d size = grid.boundsMax - grid.boundsMin;
    const Vec3d u((worldPosition.x - grid.boundsMin.x) / size.x,
                  (worldPosition.y - grid.boundsMin.y) / size.y,
                  (worldPosition.z - grid.boundsMin.z) / size.z);
    if (u.x < 0.0 || u.y < 0.0 || u.z < 0.0 || u.x > 1.0 || u.y > 1.0 || u.z > 1.0) {
        return false;
    }

    IntVec3 cell;
    Vec3d fraction;
    for (int axis = 0; axis < 3; ++axis) {
        const int32 resolution = Component(grid.topResolution, axis);
        const double scaled = (axis == 0 ? u.x : (axis == 1 ? u.y : u.z)) * resolution;
        const double whole = PlatformMath::Floor(scaled);
        const int32 index = math::Min(static_cast<int32>(whole), resolution - 1);
        (axis == 0 ? cell.x : (axis == 1 ? cell.y : cell.z)) = index;
        (axis == 0 ? fraction.x : (axis == 1 ? fraction.y : fraction.z)) = scaled - whole;
    }

    const uint32 top = reference.top[LinearOf(cell, grid.topResolution)];
    if (!HeterogeneousVolumeGridCellAllocated(top)) {
        return false;
    }

    const auto cellVoxel = [](const Vec3d& at, int32 resolution) noexcept {
        const auto axisIndex = [resolution](double value) noexcept {
            return math::Clamp(static_cast<int32>(PlatformMath::Floor(value * resolution)), 0,
                               resolution - 1);
        };
        return IntVec3(axisIndex(at.x), axisIndex(at.y), axisIndex(at.z));
    };

    uint32 bottom = top;
    Vec3d at = fraction;
    if (grid.options.indirection) {
        const int32 resolution = static_cast<int32>(HeterogeneousVolumeGridCellResolution(top));
        const Vec3d q = at * static_cast<double>(resolution);
        const IntVec3 indirectionCell = cellVoxel(at, resolution);
        bottom = reference.indirection[HeterogeneousVolumeGridCellIndex(top) +
                                       HeterogeneousVolumeMortonEncode3(indirectionCell)];
        if (!HeterogeneousVolumeGridCellAllocated(bottom)) {
            return false;
        }

        at = Vec3d(q.x - PlatformMath::Floor(q.x), q.y - PlatformMath::Floor(q.y),
                   q.z - PlatformMath::Floor(q.z));
    }

    const int32 resolution = static_cast<int32>(HeterogeneousVolumeGridCellResolution(bottom));
    voxel = static_cast<uint64>(HeterogeneousVolumeGridCellIndex(bottom)) +
            HeterogeneousVolumeMortonEncode3(cellVoxel(at, resolution));
    return true;
}

} // namespace

HeterogeneousVolumeVoxelGridOptions
HeterogeneousVolumeVoxelGridOptionsOf(const HeterogeneousVolumeSettings& settings) noexcept {
    HeterogeneousVolumeVoxelGridOptions options;
    options.orthoGrid = settings.orthoGrid;
    options.shadingRateInFrustum = math::Max(settings.shadowShadingRate, 0.1f);
    options.shadingRateOutOfFrustum =
        math::Max(static_cast<float>(settings.shadowOutOfFrustumShadingRate), 0.1f);
    options.jitter = settings.shadowGridJitter;
    const uint64 megabytes =
        static_cast<uint64>(math::Max(settings.orthoGridMaxBottomLevelMemoryMb, 1));
    options.bottomVoxelCount = megabytes * 1000000u / HeterogeneousVolumeVoxelGridBytesPerVoxel;
    options.bottomLevelResolution = math::Clamp(settings.gridBottomLevelResolution, 1,
                                                HeterogeneousVolumeVoxelGridMaxCellResolution);
    options.homogeneousAggregation = settings.gridHomogeneousAggregation;
    options.homogeneousThreshold = settings.gridHomogeneousThreshold;
    options.indirection = settings.gridIndirection;
    options.indirectionResolution = math::Clamp(settings.gridIndirectionResolution, 1,
                                                HeterogeneousVolumeVoxelGridMaxCellResolution);
    options.minVoxelSizeInFrustum = math::Max(settings.gridMinVoxelSizeInFrustum, 0.01f);
    options.minVoxelSizeOutsideFrustum = math::Max(settings.gridMinVoxelSizeOutsideFrustum, 0.01f);
    options.stepSize = math::Max(settings.shadowGridStepSize, 0.01f);
    return options;
}

bool HeterogeneousVolumeShadowPipelineGrid(const HeterogeneousVolumeSettings& settings) noexcept {
    return math::Clamp(settings.shadowPipeline, 0, 1) == 1;
}

double HeterogeneousVolumeVoxelGridPixelWidth(const HeterogeneousVolumeSettings& settings,
                                              const RenderView& view) noexcept {
    if (view.projection != ViewProjection::Perspective || view.renderSize.x <= 0) {
        return 0.0;
    }

    const double halfWidth = static_cast<double>(view.renderSize.x) * 0.5 /
                             static_cast<double>(HeterogeneousVolumeDownsampleFactor(settings));
    return view.tanHalfFov[0] / halfWidth;
}

void HeterogeneousVolumeVoxelGridFrustumPlanes(const RenderView& view,
                                               Vector4<double> (&out)[5]) noexcept {
    constexpr double NearDepth = 1.0;
    constexpr double FarDepth = 1.0e-6;
    const auto corner = [&view](double x, double y, double depth) noexcept {
        const Vector4<double> point =
            view.clipToTranslatedWorld.TransformVector4(Vector4<double>(x, y, depth, 1.0));
        return Vec3d(point.x / point.w, point.y / point.w, point.z / point.w);
    };
    // UE BoxIntersectsViewFrustum: W_xyz는 화면 x(왼 −1·오른 1), y(아래 −1·위 1), 깊이(near·far)다.
    const Vec3d w000 = corner(-1.0, -1.0, NearDepth);
    const Vec3d w100 = corner(1.0, -1.0, NearDepth);
    const Vec3d w010 = corner(-1.0, 1.0, NearDepth);
    const Vec3d w110 = corner(1.0, 1.0, NearDepth);
    const Vec3d w001 = corner(-1.0, -1.0, FarDepth);
    const Vec3d w101 = corner(1.0, -1.0, FarDepth);
    const Vec3d w011 = corner(-1.0, 1.0, FarDepth);
    const auto plane = [](const Vec3d& p0, const Vec3d& p1, const Vec3d& p2) noexcept {
        const Vec3d normal = Cross(p1 - p0, p2 - p0).NormalizedOr(Vec3d(0.0, 0.0, 0.0));
        return Vector4<double>(normal, -Dot(normal, p0));
    };
    out[0] = plane(w000, w010, w100);
    out[1] = plane(w100, w110, w101);
    out[2] = plane(w010, w011, w110);
    out[3] = plane(w000, w001, w010);
    out[4] = plane(w000, w100, w001);
}

bool HeterogeneousVolumeVoxelGridBoxInFrustum(const Vector4<double> (&planes)[5],
                                              const Vec3d& center, const Vec3d& extent) noexcept {
    for (const Vector4<double>& plane : planes) {
        const Vec3d normal(plane.x, plane.y, plane.z);
        if (Dot(center, normal) + plane.w > Dot(extent, normal.GetAbs())) {
            return false;
        }
    }

    return true;
}

HeterogeneousVolumeGridReferenceView
MakeHeterogeneousVolumeGridView(const HeterogeneousVolumeSettings& settings, const RenderView& view,
                                const Vec3d& origin) noexcept {
    HeterogeneousVolumeGridReferenceView out;
    Vector4<double> planes[HeterogeneousVolumeVoxelGridFrustumPlaneCount];
    HeterogeneousVolumeVoxelGridFrustumPlanes(view, planes);
    // translated(P − 카메라) 평면을 격자 공간(Q = P − O)으로 옮긴다: d_g = d + n·(O − 카메라).
    const Vec3d shift = origin - view.cameraLocation;
    for (uint32 index = 0; index < HeterogeneousVolumeVoxelGridFrustumPlaneCount; ++index) {
        const Vec3d normal(planes[index].x, planes[index].y, planes[index].z);
        out.planes[index] = Vector4<double>(normal, planes[index].w + Dot(normal, shift));
    }

    out.cameraPosition = view.cameraLocation - origin;
    out.forward = view.viewToTranslatedWorld.TransformVector(Vec3d(0.0, 0.0, 1.0))
                      .NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    out.pixelWidth = HeterogeneousVolumeVoxelGridPixelWidth(settings, view);
    return out;
}

Result<void>
SetupHeterogeneousVolumeVoxelGrid(const HeterogeneousVolumeSettings& settings,
                                  Span<const HeterogeneousVolumeVoxelGridSource> sources,
                                  HeterogeneousVolumeVoxelGrid& out) noexcept {
    out.volumes.Clear();
    out.views.Clear();
    out.origin = Vec3d(0.0, 0.0, 0.0);
    out.boundsMin = Vec3d(0.0, 0.0, 0.0);
    out.boundsMax = Vec3d(0.0, 0.0, 0.0);
    out.minimumVoxelSize = 0.0f;
    out.topResolution = IntVec3(0, 0, 0);
    out.options = HeterogeneousVolumeVoxelGridOptionsOf(settings);
    if (!out.options.orthoGrid) {
        return {};
    }

    // 격자 볼륨: view 순서·목록 순서의 첫 등장 castShadow 볼륨(UE
    // CollectHeterogeneousVolumeMeshBatches).
    for (const HeterogeneousVolumeVoxelGridSource& source : sources) {
        if (source.volumes == nullptr) {
            continue;
        }

        for (const HeterogeneousVolumeViewItem& item : source.volumes->volumes) {
            if (!item.desc.castShadow) {
                continue;
            }

            bool seen = false;
            for (const HeterogeneousVolumeViewItem& existing : out.volumes) {
                seen = seen || existing.row == item.row;
            }

            if (!seen) {
                if (auto pushed = out.volumes.TryPushBack(item); !pushed) {
                    return pushed;
                }
            }
        }
    }

    if (out.volumes.IsEmpty()) {
        return {};
    }

    // bounds·최소 voxel(UE CalcGlobalBoundsAndMinimumVoxelSize — view마다 모든 격자 볼륨).
    const HeterogeneousVolumeVoxelGridOptions& options = out.options;
    const double maximum = NumericLimits<double>::Max();
    Vec3d boundsMin(maximum, maximum, maximum);
    Vec3d boundsMax = -boundsMin;
    bool anyView = false;
    float minimumVoxelSize = options.minVoxelSizeOutsideFrustum;
    for (const HeterogeneousVolumeVoxelGridSource& source : sources) {
        if (source.view == nullptr) {
            continue;
        }

        const RenderView& view = *source.view;
        if (!anyView) {
            out.origin = view.cameraLocation;
        }

        if (auto pushed =
                out.views.TryPushBack(MakeHeterogeneousVolumeGridView(settings, view, out.origin));
            !pushed) {
            return pushed;
        }

        const double pixelWidth = HeterogeneousVolumeVoxelGridPixelWidth(settings, view);
        float viewMinimum = options.minVoxelSizeOutsideFrustum;
        Vec3d aggregateMin(maximum, maximum, maximum);
        Vec3d aggregateMax = -aggregateMin;
        for (const HeterogeneousVolumeViewItem& item : out.volumes) {
            const HeterogeneousVolumeBounds& bounds = item.worldBounds;
            const Vec3d low = bounds.origin - bounds.extent;
            const Vec3d high = bounds.origin + bounds.extent;
            aggregateMin = Vec3d(math::Min(aggregateMin.x, low.x), math::Min(aggregateMin.y, low.y),
                                 math::Min(aggregateMin.z, low.z));
            aggregateMax =
                Vec3d(math::Max(aggregateMax.x, high.x), math::Max(aggregateMax.y, high.y),
                      math::Max(aggregateMax.z, high.z));
            const Containment containment = ClassifyContainment(
                view.frustum, Box<double>(low - view.cameraLocation, high - view.cameraLocation));
            const bool inFrustum =
                containment == Containment::Inside || containment == Containment::Intersecting;
            const double rate =
                inFrustum ? options.shadingRateInFrustum : options.shadingRateOutOfFrustum;
            const double distance = math::Max(
                (bounds.origin - view.cameraLocation).Length() - bounds.sphereRadius, 0.0);
            const float width = math::Max(static_cast<float>(rate * distance * pixelWidth),
                                          item.desc.minimumVoxelSize);
            viewMinimum = math::Min(width, viewMinimum);
        }

        const Containment aggregate =
            ClassifyContainment(view.frustum, Box<double>(aggregateMin - view.cameraLocation,
                                                          aggregateMax - view.cameraLocation));
        if (aggregate == Containment::Inside || aggregate == Containment::Intersecting) {
            viewMinimum = math::Max(viewMinimum, options.minVoxelSizeInFrustum);
        }

        boundsMin =
            Vec3d(math::Min(boundsMin.x, aggregateMin.x), math::Min(boundsMin.y, aggregateMin.y),
                  math::Min(boundsMin.z, aggregateMin.z));
        boundsMax =
            Vec3d(math::Max(boundsMax.x, aggregateMax.x), math::Max(boundsMax.y, aggregateMax.y),
                  math::Max(boundsMax.z, aggregateMax.z));
        minimumVoxelSize = math::Min(minimumVoxelSize, viewMinimum);
        anyView = true;
    }

    if (!anyView) {
        out.volumes.Clear();
        out.views.Clear();
        return {};
    }

    // top 해상도(UE CalculateTopLevelGridResolution).
    const double child =
        static_cast<double>(options.bottomLevelResolution) *
        static_cast<double>(options.indirection ? options.indirectionResolution : 1) *
        static_cast<double>(minimumVoxelSize);
    const Vec3d size = boundsMax - boundsMin;
    const auto axisResolution = [child](double extent, int32 limit) noexcept {
        const double cells = PlatformMath::Ceil(extent / child);
        return static_cast<int32>(math::Clamp(cells, 1.0, static_cast<double>(limit)));
    };
    out.boundsMin = boundsMin;
    out.boundsMax = boundsMax;
    out.minimumVoxelSize = minimumVoxelSize;
    out.topResolution = IntVec3(axisResolution(size.x, HeterogeneousVolumeVoxelGridMaxTopXY),
                                axisResolution(size.y, HeterogeneousVolumeVoxelGridMaxTopXY),
                                axisResolution(size.z, HeterogeneousVolumeVoxelGridMaxTopZ));
    return {};
}

uint32 HeterogeneousVolumeMortonEncode3(const IntVec3& voxel) noexcept {
    const auto spread = [](uint32 x) noexcept {
        x &= 0x000003ffu;
        x = (x | (x << 16)) & 0x030000ffu;
        x = (x | (x << 8)) & 0x0300f00fu;
        x = (x | (x << 4)) & 0x030c30c3u;
        x = (x | (x << 2)) & 0x09249249u;
        return x;
    };
    return spread(static_cast<uint32>(voxel.x)) | (spread(static_cast<uint32>(voxel.y)) << 1) |
           (spread(static_cast<uint32>(voxel.z)) << 2);
}

IntVec3 HeterogeneousVolumeMortonDecode3(uint32 code) noexcept {
    const auto compact = [](uint32 x) noexcept {
        x &= 0x09249249u;
        x = (x | (x >> 2)) & 0x030c30c3u;
        x = (x | (x >> 4)) & 0x0300f00fu;
        x = (x | (x >> 8)) & 0x030000ffu;
        x = (x | (x >> 16)) & 0x000003ffu;
        return static_cast<int32>(x);
    };
    return IntVec3(compact(code), compact(code >> 1), compact(code >> 2));
}

void PackHeterogeneousVolumeGridHalf3(const Vec3& value, uint32 (&out)[2]) noexcept {
    out[0] = static_cast<uint32>(Float16::FromFloat(value.x).bits) |
             (static_cast<uint32>(Float16::FromFloat(value.y).bits) << 16);
    out[1] = static_cast<uint32>(Float16::FromFloat(value.z).bits);
}

Vec3 UnpackHeterogeneousVolumeGridHalf3(uint32 first, uint32 second) noexcept {
    return Vec3(Float16::FromBits(static_cast<uint16>(first & 0xFFFFu)).ToFloat(),
                Float16::FromBits(static_cast<uint16>(first >> 16)).ToFloat(),
                Float16::FromBits(static_cast<uint16>(second & 0xFFFFu)).ToFloat());
}

Result<void>
BuildHeterogeneousVolumeGridReference(const HeterogeneousVolumeVoxelGrid& grid, const Vec3d& origin,
                                      Span<const HeterogeneousVolumeGridReferenceView> views,
                                      Span<const HeterogeneousVolumeGridReferenceVolume> volumes,
                                      HeterogeneousVolumeGridReference& out) noexcept {
    if (grid.IsEmpty() || grid.options.jitter) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const HeterogeneousVolumeVoxelGridOptions& options = grid.options;
    const uint64 topCount = grid.TopCellCount();
    const uint64 indirectionCount = grid.IndirectionCellCount();
    const uint64 bottomCount = options.bottomVoxelCount;
    if (auto filled = ResizeFilled(out.top, topCount, HeterogeneousVolumeVoxelGridClearValue);
        !filled) {
        return filled;
    }

    if (auto filled =
            ResizeFilled(out.indirection, indirectionCount, HeterogeneousVolumeVoxelGridClearValue);
        !filled) {
        return filled;
    }

    Array<uint32>* const bottoms[] = {&out.extinction, &out.emission, &out.scattering};
    for (Array<uint32>* bottom : bottoms) {
        if (auto filled = ResizeFilled(*bottom, 2 * bottomCount, 0u); !filled) {
            return filled;
        }
    }

    out.indirectionAllocated = 0;
    out.rasterTiles = 0;
    out.bottomAllocated = 0;
    const GridFrame frame = MakeFrame(grid, origin);

    // voxel 크기(UE TopLevelGridCalculateVoxelSize — 칸마다 view·볼륨 차례 min).
    for (uint32 linear = 0; linear < topCount; ++linear) {
        Vec3 low;
        Vec3 high;
        CellBounds(frame, CellOf(linear, frame.resolution), low, high);
        const Vec3 center = (low + high) * 0.5f;
        const Vec3 extent = (high - low) * 0.5f;
        for (const HeterogeneousVolumeGridReferenceView& view : views) {
            Vec4 planes[HeterogeneousVolumeVoxelGridFrustumPlaneCount];
            for (uint32 plane = 0; plane < HeterogeneousVolumeVoxelGridFrustumPlaneCount; ++plane) {
                planes[plane] = Vec4(view.planes[plane]);
            }

            const Vec3 camera(view.cameraPosition);
            const Vec3 forward(view.forward);
            for (const HeterogeneousVolumeGridReferenceVolume& volume : volumes) {
                const HeterogeneousVolumeBounds& bounds = volume.item->worldBounds;
                const Vec3 volumeMin(bounds.origin - bounds.extent - origin);
                const Vec3 volumeMax(bounds.origin + bounds.extent - origin);
                if (!BoxesOverlap(volumeMin, volumeMax, low, high)) {
                    continue;
                }

                float size = options.minVoxelSizeOutsideFrustum;
                float rate = options.shadingRateOutOfFrustum;
                if (BoxInPlanes(planes, center, extent)) {
                    size = math::Max(volume.item->desc.minimumVoxelSize,
                                     options.minVoxelSizeInFrustum);
                    rate = options.shadingRateInFrustum;
                }

                const float distance =
                    math::Max(Dot(center - camera, forward) - extent.Length(), 0.0f);
                size = math::Max(distance * static_cast<float>(view.pixelWidth) * rate, size);
                if (HeterogeneousVolumeGridCellAllocated(out.top[linear])) {
                    size = math::Min(size, platform::BitCast<float>(out.top[linear]));
                }

                out.top[linear] = platform::BitCast<uint32>(size);
            }
        }
    }

    // 할당(UE AllocateBottomLevelGrid — 칸 번호 순).
    const uint64 indirectionCapacity = indirectionCount;
    for (uint32 linear = 0; linear < topCount; ++linear) {
        if (!HeterogeneousVolumeGridCellAllocated(out.top[linear])) {
            continue;
        }

        const float size = platform::BitCast<float>(out.top[linear]);
        Vec3 low;
        Vec3 high;
        CellBounds(frame, CellOf(linear, frame.resolution), low, high);
        const Vec3 cellSize = high - low;
        const IntVec3 resolution(
            NextPowerOfTwo(static_cast<int32>(PlatformMath::Ceil(cellSize.x / size))),
            NextPowerOfTwo(static_cast<int32>(PlatformMath::Ceil(cellSize.y / size))),
            NextPowerOfTwo(static_cast<int32>(PlatformMath::Ceil(cellSize.z / size))));
        if (options.indirection) {
            // UE int3 ÷ int3 — 정수 나눗셈이라 ceil이 뜻이 없다.
            int32 indirection = 0;
            for (int axis = 0; axis < 3; ++axis) {
                const int32 cells =
                    math::Clamp(Component(resolution, axis) / options.bottomLevelResolution, 1,
                                HeterogeneousVolumeVoxelGridMaxCellResolution);
                indirection = math::Max(indirection, cells);
            }

            const uint64 count = static_cast<uint64>(indirection * indirection * indirection);
            const uint64 start = out.indirectionAllocated;
            out.indirectionAllocated += count;
            if (start + count > indirectionCapacity) {
                out.indirectionAllocated = indirectionCapacity;
                out.top[linear] =
                    PackHeterogeneousVolumeGridCell(HeterogeneousVolumeVoxelGridEmptyIndex, 0u);
            } else {
                out.top[linear] = PackHeterogeneousVolumeGridCell(static_cast<uint32>(start),
                                                                  static_cast<uint32>(indirection));
            }
        } else {
            int32 bottom = 0;
            for (int axis = 0; axis < 3; ++axis) {
                bottom = math::Max(bottom, math::Clamp(Component(resolution, axis), 1,
                                                       options.bottomLevelResolution));
            }

            out.top[linear] = PackHeterogeneousVolumeGridCell(
                HeterogeneousVolumeVoxelGridEmptyIndex, static_cast<uint32>(bottom));
        }
    }

    // raster tile(UE GenerateRasterTiles — 칸 번호 순, (칸, 칸 안 번호)).
    const uint64 maxTiles = grid.MaxRasterTiles();
    Array<uint32> tiles(out.top.GetAllocator());
    if (auto filled = ResizeFilled(tiles, 2 * maxTiles, 0u); !filled) {
        return filled;
    }

    for (uint32 linear = 0; linear < topCount; ++linear) {
        const uint32 resolution = HeterogeneousVolumeGridCellResolution(out.top[linear]);
        if (resolution == 0) {
            continue;
        }

        const uint64 count = options.indirection ? resolution * resolution * resolution : 1u;
        const uint64 offset = out.rasterTiles;
        out.rasterTiles += count;
        if (offset + count <= maxTiles) {
            for (uint64 index = 0; index < count; ++index) {
                tiles[2 * (offset + index)] = linear;
                tiles[2 * (offset + index) + 1] = static_cast<uint32>(index);
            }
        } else {
            out.rasterTiles = maxTiles;
        }
    }

    // 래스터(UE RasterizeBottomLevelOrthoGridCS — 볼륨 순, tile 순).
    const int32 bottomResolution = options.bottomLevelResolution;
    const uint32 groupSize = HeterogeneousVolumeVoxelGridGroupSize;
    TileSamples samples;
    for (const HeterogeneousVolumeGridReferenceVolume& volume : volumes) {
        const RenderHeterogeneousVolumeDesc& desc = volume.item->desc;
        const Mat4d instanceToWorld = desc.instanceToLocal * desc.localToWorld;
        auto inverse = instanceToWorld.TryInverse();
        if (!inverse) {
            continue;
        }

        const Mat4d worldToInstance = inverse.Value();
        const float worldVoxelLength =
            static_cast<float>((instanceToWorld.TransformPoint(Vec3d(1.0, 1.0, 1.0)) -
                                instanceToWorld.TransformPoint(Vec3d(0.0, 0.0, 0.0)))
                                   .Length());
        const HeterogeneousVolumeBounds& bounds = volume.item->worldBounds;
        const Vec3 volumeMin(bounds.origin - bounds.extent - origin);
        const Vec3 volumeMax(bounds.origin + bounds.extent - origin);
        for (uint64 tile = 0; tile < out.rasterTiles; ++tile) {
            const uint32 linear = tiles[2 * tile];
            const uint32 offset = tiles[2 * tile + 1];
            Vec3 low;
            Vec3 high;
            CellBounds(frame, CellOf(linear, frame.resolution), low, high);
            if (!BoxesOverlap(volumeMin, volumeMax, low, high)) {
                continue;
            }

            const uint32 top = out.top[linear];
            int32 resolution = static_cast<int32>(HeterogeneousVolumeGridCellResolution(top));
            if (options.indirection) {
                resolution *= bottomResolution;
            }

            const IntVec3 tileCell = HeterogeneousVolumeMortonDecode3(offset);
            const IntVec3 base(tileCell.x * static_cast<int32>(groupSize),
                               tileCell.y * static_cast<int32>(groupSize),
                               tileCell.z * static_cast<int32>(groupSize));
            SampleTile(volume, origin, worldToInstance, worldVoxelLength, low, high - low, base,
                       IntVec3(resolution, resolution, resolution), samples);

            // 묶음 합(나무 합 — UE 경쟁 루프 대신, 47.5f절 결정).
            Vec3 sums[GroupVoxels];
            for (uint32 thread = 0; thread < GroupVoxels; ++thread) {
                sums[thread] = samples.extinction[thread];
            }

            const Vec3 extinctionSum = TreeSum(sums);
            for (uint32 thread = 0; thread < GroupVoxels; ++thread) {
                sums[thread] = samples.emission[thread];
            }

            const Vec3 emissionSum = TreeSum(sums);
            for (uint32 thread = 0; thread < GroupVoxels; ++thread) {
                sums[thread] = samples.scattering[thread];
            }

            const Vec3 scatteringSum = TreeSum(sums);
            const int32 allocatedResolution = options.indirection ? bottomResolution : resolution;
            const uint32 voxelCount = static_cast<uint32>(
                allocatedResolution * allocatedResolution * allocatedResolution);
            const float inverseCount = 1.0f / static_cast<float>(voxelCount);
            const Vec3 extinctionMean = extinctionSum * inverseCount;
            const Vec3 emissionMean = emissionSum * inverseCount;
            const Vec3 scatteringMean = scatteringSum * inverseCount;
            uint32 count = voxelCount;
            uint32 countResolution = static_cast<uint32>(allocatedResolution);
            bool homogeneous = false;
            if (options.homogeneousAggregation) {
                float variances[GroupVoxels];
                float zeros[GroupVoxels];
                for (uint32 thread = 0; thread < GroupVoxels; ++thread) {
                    const Vec3 delta = extinctionMean - samples.extinction[thread];
                    variances[thread] = Dot(delta, delta);
                    zeros[thread] = AllBelow(samples.extinction[thread],
                                             HeterogeneousVolumeVoxelGridEmptyVoxelThreshold)
                                        ? 1.0f
                                        : 0.0f;
                }

                const float varianceSum = TreeSum(variances);
                const float zeroCrossings = TreeSum(zeros);
                // k − 1 = 0이면 분산 0이다(UE NaN — 47.5f절 결정).
                const float variance =
                    voxelCount > 1 ? varianceSum / static_cast<float>(voxelCount - 1) : 0.0f;
                const float relativeError =
                    PlatformMath::Sqrt(variance * inverseCount) / Luminance(extinctionMean);
                if (relativeError < options.homogeneousThreshold &&
                    zeroCrossings <
                        static_cast<float>(HeterogeneousVolumeVoxelGridMaxEmptyVoxels)) {
                    homogeneous = true;
                    count = 1;
                    countResolution = 1;
                }
            }

            uint32* slot = options.indirection
                               ? &out.indirection[HeterogeneousVolumeGridCellIndex(top) + offset]
                               : &out.top[linear];
            const bool wasAllocated = HeterogeneousVolumeGridCellAllocated(*slot);
            if (!wasAllocated) {
                if (!AnyAbove(extinctionSum, HeterogeneousVolumeVoxelGridZeroThreshold)) {
                    continue;
                }

                const uint64 start = out.bottomAllocated;
                out.bottomAllocated += count;
                if (start + count > bottomCount) {
                    out.bottomAllocated = bottomCount;
                    *slot =
                        PackHeterogeneousVolumeGridCell(HeterogeneousVolumeVoxelGridEmptyIndex, 0u);
                } else {
                    *slot = PackHeterogeneousVolumeGridCell(static_cast<uint32>(start),
                                                            countResolution);
                }
            }

            if (!HeterogeneousVolumeGridCellAllocated(*slot)) {
                continue;
            }

            // 쓰기: 기록된 해상도 k′칸에 자기 값(같은 k·비균질) 또는 평균을 더한다(47.5f절 결정).
            const uint32 recorded = HeterogeneousVolumeGridCellResolution(*slot);
            const uint32 recordedCount = recorded * recorded * recorded;
            const bool own = !homogeneous && recordedCount == count;
            const uint64 start = HeterogeneousVolumeGridCellIndex(*slot);
            for (uint32 thread = 0; thread < recordedCount && thread < GroupVoxels; ++thread) {
                Vec3 extinction = own ? samples.extinction[thread] : extinctionMean;
                Vec3 emission = own ? samples.emission[thread] : emissionMean;
                Vec3 scattering = own ? samples.scattering[thread] : scatteringMean;
                const uint64 voxel = start + thread;
                if (wasAllocated) {
                    extinction = extinction + LoadHalf3(out.extinction, voxel);
                    emission = emission + LoadHalf3(out.emission, voxel);
                    scattering = scattering + LoadHalf3(out.scattering, voxel);
                }

                StoreHalf3(out.extinction, voxel, extinction);
                StoreHalf3(out.emission, voxel, emission);
                StoreHalf3(out.scattering, voxel, scattering);
            }
        }
    }

    return {};
}

Vec3 SampleHeterogeneousVolumeGridReference(const HeterogeneousVolumeVoxelGrid& grid,
                                            const HeterogeneousVolumeGridReference& reference,
                                            const Vec3d& worldPosition) noexcept {
    uint64 voxel = 0;
    if (!GridVoxel(grid, reference, worldPosition, voxel) ||
        2 * voxel + 1 >= reference.extinction.Size()) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    return LoadHalf3(reference.extinction, voxel);
}

HeterogeneousVolumeGridMarch
MarchHeterogeneousVolumeGridReference(const HeterogeneousVolumeVoxelGrid& grid,
                                      const HeterogeneousVolumeGridReference& reference,
                                      const Vec3d& start, const Vec3d& direction, double length,
                                      const HeterogeneousVolumeGridMarchOptions& options) noexcept {
    HeterogeneousVolumeGridMarch march;
    march.list.maxSampleCount = options.maxSampleCount;
    // 격자 box와 [0, 길이] 교차(UE IntersectAABB).
    double t0 = 0.0;
    double t1 = length;
    for (int axis = 0; axis < 3 && !grid.IsEmpty(); ++axis) {
        const double from = axis == 0 ? start.x : (axis == 1 ? start.y : start.z);
        const double along = axis == 0 ? direction.x : (axis == 1 ? direction.y : direction.z);
        const double low =
            axis == 0 ? grid.boundsMin.x : (axis == 1 ? grid.boundsMin.y : grid.boundsMin.z);
        const double high =
            axis == 0 ? grid.boundsMax.x : (axis == 1 ? grid.boundsMax.y : grid.boundsMax.z);
        const double a = (low - from) / along;
        const double b = (high - from) / along;
        t0 = math::Max(t0, math::Min(a, b));
        t1 = math::Min(t1, math::Max(a, b));
    }

    if (grid.IsEmpty() || !(t1 - t0 > 0.0)) {
        HeterogeneousVolumeAvsmEmpty(march.list);
        return march;
    }

    float step = math::Max(options.stepSize, 0.01f);
    const float diagonal = static_cast<float>((grid.boundsMax - grid.boundsMin).Length());
    const int32 maxStepCount = math::Max(options.maxStepCount, 1);
    if (diagonal / step > static_cast<float>(maxStepCount)) {
        step = diagonal / static_cast<float>(maxStepCount);
    }

    const uint32 count =
        math::Max(static_cast<uint32>(PlatformMath::Ceil(static_cast<float>(t1 - t0) / step)), 1u);
    Vec3 transmittance(1.0f, 1.0f, 1.0f);
    Vec3 expectedExtinction(0.0f, 0.0f, 0.0f);
    Vec3 expectedTransmittance(1.0f, 1.0f, 1.0f);
    uint32 prev = HeterogeneousVolumeAvsmNull;
    uint32 index = 0;
    float t = static_cast<float>(t0);
    for (uint32 i = 0; i < count; ++i) {
        t = math::Min(static_cast<float>(t0) + step * (options.jitter + static_cast<float>(i)),
                      static_cast<float>(t1));
        const Vec3 extinction = SampleHeterogeneousVolumeGridReference(
            grid, reference, start + direction * static_cast<double>(t));
        transmittance = transmittance * ExpNegative(extinction * step);
        ++march.steps;
        if (index == 0) {
            HeterogeneousVolumeAvsmAddSample(march.list, {t, transmittance.x}, prev, index);
            expectedExtinction = extinction;
            expectedTransmittance = transmittance;
        } else {
            expectedTransmittance = expectedTransmittance * ExpNegative(expectedExtinction * step);
            const Vec3 error = transmittance - expectedTransmittance;
            const float absoluteError = error.Length();
            const float relativeError = (error / expectedTransmittance).Length();
            if (absoluteError > options.absoluteErrorThreshold &&
                relativeError > options.relativeErrorThreshold) {
                HeterogeneousVolumeAvsmAddOrReplaceSample(march.list, {t, transmittance.x},
                                                          options.compression, prev, index);
                expectedExtinction = extinction;
                expectedTransmittance = transmittance;
            }
        }

        if (AllBelow(transmittance, TransmittanceEpsilon)) {
            transmittance = Vec3(0.0f, 0.0f, 0.0f);
            break;
        }
    }

    HeterogeneousVolumeAvsmFinish(march.list, {t, transmittance.x}, prev, index);
    march.transmittance = transmittance;
    return march;
}

} // namespace rocks::render
