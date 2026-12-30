#include <Renderer/LocalFogVolume.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderLocalFogVolumeTable.h>
#include <Renderer/RenderView.h>

// 지역 안개 볼륨 view 목록·tile 컬링·CPU 참조다(Docs/Design/Renderer 40.5e절 LFV1). 식은 UE
// LocalFogVolumeCommon.ush:168–435와 같다.
namespace rocks::render {

namespace {

// cm → m(UE CENTIMETER_TO_METER)다.
constexpr double LocalFogVolumeCentimeterToMeter = 0.01;
// 높이 적분의 방향 하한과 지수 하한(UE SafeDirThreshold 1e-4·Factor0 −80)이다.
constexpr double LocalFogVolumeSafeDirection = 1.0e-4;
constexpr double LocalFogVolumeMinExponent = -80.0;
// tile 평면을 만드는 두 장치 깊이(reversed-Z — 근평면 1, 그 앞 0.5)다.
constexpr double LocalFogVolumeNearDeviceZ = 1.0;
constexpr double LocalFogVolumeInnerDeviceZ = 0.5;
constexpr double LocalFogVolumeFourPi = 4.0 * math::Pi<double>;

struct LocalFogVolumeSortEntry {
    uint32 priorityKey = 0;
    double distance = 0.0;
    uint32 row = 0;
};

// 키 내림차순(UE FLocalFogVolumeSortKey operator< — PackedData >)이다.
bool LocalFogVolumeSortsBefore(const LocalFogVolumeSortEntry& a,
                               const LocalFogVolumeSortEntry& b) noexcept {
    if (a.priorityKey != b.priorityKey) {
        return a.priorityKey > b.priorityKey;
    }

    if (a.distance != b.distance) {
        return a.distance > b.distance;
    }

    return a.row > b.row;
}

Vec3d LocalFogVolumeVec3d(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

// clip (x, y, 장치 깊이)를 translated world로 푼다.
Vec3d LocalFogVolumeUnproject(const RenderView& view, double x, double y, double deviceZ) noexcept {
    const Vector4<double> clip(x, y, deviceZ, 1.0);
    const Vector4<double> world = view.clipToTranslatedWorld.TransformVector4(clip);
    return Vec3d(world.x / world.w, world.y / world.w, world.z / world.w);
}

// 점 inside가 앞면(양수)이 되게 a·b·c 평면을 만든다(만들지 못하면 거짓 — 그 평면은 컬링하지
// 않는다).
bool LocalFogVolumeInwardPlane(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& inside,
                               Plane<double>& out) noexcept {
    auto plane = Plane<double>::TryFromPoints(a, b, c);
    if (!plane) {
        return false;
    }

    out = plane.Value();
    if (out.SignedDistance(inside) < 0.0) {
        out = Plane<double>(-out.normal, -out.distance);
    }

    return true;
}

double LocalFogVolumePhase(double g, double cosTheta) noexcept {
    const double numerator = 1.0 - g * g;
    const double denominator = 1.0 + g * g + 2.0 * g * cosTheta;
    return numerator /
           (LocalFogVolumeFourPi * denominator * platform::PlatformMath::Sqrt(denominator));
}

Vec3d LocalFogVolumeMultiply(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

} // namespace

Result<void> BuildLocalFogVolumeView(const RenderLocalFogVolumeTable& table,
                                     const LocalFogVolumeSettings& settings, const RenderView& view,
                                     LocalFogVolumeView& out) noexcept {
    out.instances.Clear();
    out.tileData.Clear();
    out.tiles = IntVec2(0, 0);
    out.tilePixelSize = math::Clamp(settings.tilePixelSize, LocalFogVolumeMinTilePixelSize,
                                    LocalFogVolumeMaxTilePixelSize);
    const uint32 maxInstances = math::Clamp(settings.tileMaxInstanceCount, uint32{1},
                                            LocalFogVolumeMaxTileMaxInstanceCount);
    out.tileStride = maxInstances + 1;
    out.globalStartDistance =
        math::Max(settings.globalStartDistance, LocalFogVolumeMinGlobalStartDistance);
    if (!settings.enabled) {
        return Result<void>::Success();
    }

    Array<LocalFogVolumeSortEntry> entries(out.instances.GetAllocator());
    if (auto reserved = entries.TryEnsureCapacity(table.LiveCount()); !reserved) {
        return reserved;
    }

    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!table.IsRowAlive(row)) {
            continue;
        }

        const RenderLocalFogVolumeDesc& desc = table.Desc(row);
        // 두 소멸이 모두 0이면 보이지 않는다(UE GetLocalFogVolumeViewSortingData).
        if (!desc.visible ||
            (desc.radialFogExtinction <= 0.0f && desc.heightFogExtinction <= 0.0f)) {
            continue;
        }

        LocalFogVolumeSortEntry entry;
        entry.priorityKey =
            static_cast<uint32>(LocalFogVolumeMaxSortPriority - desc.fogSortPriority);
        // UE는 float 거리 bit로 정렬한다(양수라 값 순서와 같다).
        entry.distance =
            static_cast<double>(static_cast<float>((desc.location - view.cameraLocation).Length()));
        entry.row = row;
        (void)entries.TryPushBack(entry);
    }

    // 삽입 정렬이다(볼륨 수가 작다 — 상한 전 장면 전체도 보통 수십).
    for (usize index = 1; index < entries.Size(); ++index) {
        const LocalFogVolumeSortEntry moving = entries[index];
        usize slot = index;
        while (slot > 0 && LocalFogVolumeSortsBefore(moving, entries[slot - 1])) {
            entries[slot] = entries[slot - 1];
            --slot;
        }

        entries[slot] = moving;
    }

    const usize discarded = entries.Size() > maxInstances ? entries.Size() - maxInstances : 0;
    if (auto reserved = out.instances.TryEnsureCapacity(entries.Size() - discarded); !reserved) {
        return reserved;
    }

    for (usize index = discarded; index < entries.Size(); ++index) {
        const RenderLocalFogVolumeDesc& desc = table.Desc(entries[index].row);
        LocalFogVolumeInstance instance;
        instance.center = desc.location - view.cameraLocation;
        instance.radius = desc.radius;
        instance.axisX = desc.rotation.RotateVector(Vec3d::UnitX());
        instance.axisY = desc.rotation.RotateVector(Vec3d::UnitY());
        instance.axisZ = desc.rotation.RotateVector(Vec3d::UnitZ());
        instance.startDistance = desc.fogStartDistance;
        instance.radialExtinction = desc.radialFogExtinction;
        instance.heightExtinction = desc.heightFogExtinction;
        instance.heightFalloff =
            math::Max(static_cast<double>(desc.heightFogFalloff), LocalFogVolumeSafeFalloff) *
            LocalFogVolumeFalloffScale;
        instance.heightOffset = desc.heightFogOffset;
        instance.phaseG = desc.fogPhaseG;
        instance.albedo = LocalFogVolumeVec3d(desc.fogAlbedo);
        instance.emissive = LocalFogVolumeVec3d(desc.fogEmissive);
        (void)out.instances.TryPushBack(instance);
    }

    return CullLocalFogVolumeTiles(view, out);
}

Result<void> CullLocalFogVolumeTiles(const RenderView& view, LocalFogVolumeView& out) noexcept {
    const int32 tileSize = static_cast<int32>(out.tilePixelSize);
    const IntVec2 size = view.renderSize;
    out.tiles = IntVec2(math::Max(1, (size.x + tileSize - 1) / tileSize),
                        math::Max(1, (size.y + tileSize - 1) / tileSize));
    const usize tileCount = static_cast<usize>(out.tiles.x) * static_cast<usize>(out.tiles.y);
    out.tileData.Clear();
    if (auto resized = out.tileData.TryResize(tileCount * out.tileStride); !resized) {
        return resized;
    }

    for (uint32& value : out.tileData) {
        value = 0;
    }

    if (out.instances.IsEmpty()) {
        return Result<void>::Success();
    }

    const double width = static_cast<double>(math::Max(size.x, 1));
    const double height = static_cast<double>(math::Max(size.y, 1));
    for (int32 tileY = 0; tileY < out.tiles.y; ++tileY) {
        for (int32 tileX = 0; tileX < out.tiles.x; ++tileX) {
            // tile 경계(px — 마지막 tile은 view 끝에서 자른다)의 clip 좌표다.
            const double x0 = 2.0 * (tileX * tileSize) / width - 1.0;
            const double x1 = 2.0 * math::Min((tileX + 1) * tileSize, size.x) / width - 1.0;
            const double y0 = 1.0 - 2.0 * (tileY * tileSize) / height;
            const double y1 = 1.0 - 2.0 * math::Min((tileY + 1) * tileSize, size.y) / height;
            const Vec3d nearCorners[4] = {
                LocalFogVolumeUnproject(view, x0, y0, LocalFogVolumeNearDeviceZ),
                LocalFogVolumeUnproject(view, x1, y0, LocalFogVolumeNearDeviceZ),
                LocalFogVolumeUnproject(view, x1, y1, LocalFogVolumeNearDeviceZ),
                LocalFogVolumeUnproject(view, x0, y1, LocalFogVolumeNearDeviceZ)};
            const Vec3d innerCorners[4] = {
                LocalFogVolumeUnproject(view, x0, y0, LocalFogVolumeInnerDeviceZ),
                LocalFogVolumeUnproject(view, x1, y0, LocalFogVolumeInnerDeviceZ),
                LocalFogVolumeUnproject(view, x1, y1, LocalFogVolumeInnerDeviceZ),
                LocalFogVolumeUnproject(view, x0, y1, LocalFogVolumeInnerDeviceZ)};
            const Vec3d inside = LocalFogVolumeUnproject(view, (x0 + x1) * 0.5, (y0 + y1) * 0.5,
                                                         LocalFogVolumeInnerDeviceZ);
            Plane<double> planes[5];
            bool planeValid[5] = {};
            for (uint32 edge = 0; edge < 4; ++edge) {
                const uint32 next = (edge + 1) % 4;
                planeValid[edge] = LocalFogVolumeInwardPlane(
                    nearCorners[edge], nearCorners[next], innerCorners[edge], inside, planes[edge]);
            }

            planeValid[4] = LocalFogVolumeInwardPlane(nearCorners[0], nearCorners[1],
                                                      nearCorners[2], inside, planes[4]);
            const usize base = (static_cast<usize>(tileY) * static_cast<usize>(out.tiles.x) +
                                static_cast<usize>(tileX)) *
                               out.tileStride;
            uint32 count = 0;
            for (usize index = 0; index < out.instances.Size(); ++index) {
                const LocalFogVolumeInstance& instance = out.instances[index];
                bool outside = false;
                for (uint32 plane = 0; plane < 5 && !outside; ++plane) {
                    outside = planeValid[plane] &&
                              planes[plane].SignedDistance(instance.center) < -instance.radius;
                }

                if (!outside) {
                    out.tileData[base + 1 + count] = static_cast<uint32>(index);
                    ++count;
                }
            }

            out.tileData[base] = count;
        }
    }

    return Result<void>::Success();
}

void PackLocalFogVolumeInstance(const LocalFogVolumeInstance& instance,
                                Vec4 (&out)[LocalFogVolumeInstanceFloat4Count]) noexcept {
    const auto f = [](double value) noexcept { return static_cast<float>(value); };
    out[0] =
        Vec4(f(instance.center.x), f(instance.center.y), f(instance.center.z), f(instance.radius));
    out[1] = Vec4(f(instance.axisX.x), f(instance.axisX.y), f(instance.axisX.z),
                  f(instance.startDistance));
    out[2] = Vec4(f(instance.axisY.x), f(instance.axisY.y), f(instance.axisY.z),
                  f(instance.heightOffset));
    out[3] =
        Vec4(f(instance.axisZ.x), f(instance.axisZ.y), f(instance.axisZ.z), f(instance.phaseG));
    out[4] = Vec4(f(instance.radialExtinction), f(instance.heightExtinction),
                  f(instance.heightFalloff), 0.0f);
    out[5] = Vec4(f(instance.albedo.x), f(instance.albedo.y), f(instance.albedo.z), 0.0f);
    out[6] = Vec4(f(instance.emissive.x), f(instance.emissive.y), f(instance.emissive.z), 0.0f);
}

double LocalFogVolumeRadialOpticalDepth(const Vec3d& startU, const Vec3d& dirU, double length,
                                        double extinction) noexcept {
    if (!(extinction > 0.0)) {
        return 0.0;
    }

    const double b = Dot(dirU, startU);
    const double c = Dot(startU, startU) - 1.0;
    double h = b * b - c;
    if (h < 0.0) {
        return 0.0;
    }

    h = platform::PlatformMath::Sqrt(h);
    const double length0 = math::Max(-b - h, 0.0);
    const double length1 = math::Min(math::Max(-b + h, 0.0), length);
    const auto integral = [b, c](double t) noexcept {
        return -(c * t + b * t * t + t * t * t / 3.0);
    };
    return math::Max(0.0, extinction * (integral(length1) - integral(length0)) * 0.75);
}

double LocalFogVolumeHeightOpticalDepth(const Vec3d& startU, const Vec3d& dirU, double length,
                                        double extinction, double falloff, double offset) noexcept {
    if (!(extinction > 0.0)) {
        return 0.0;
    }

    const double startHeight = startU.z - offset;
    const double sign = dirU.z >= 0.0 ? 1.0 : -1.0;
    const double safeDirection = math::Abs(dirU.z) < LocalFogVolumeSafeDirection
                                     ? LocalFogVolumeSafeDirection * sign
                                     : dirU.z;
    const double factor0 = math::Max(LocalFogVolumeMinExponent, startHeight * falloff);
    const double factor1 = safeDirection * length * falloff;
    return (extinction / (falloff * safeDirection)) *
           (platform::PlatformMath::Exp(-factor0) -
            platform::PlatformMath::Exp(-(factor0 + factor1)));
}

LocalFogVolumeSample EvaluateLocalFogVolume(const LocalFogVolumeInstance& instance,
                                            const Vec3d& rayDirection, double depthDistance,
                                            double globalStartDistance,
                                            const LocalFogVolumeLighting& lighting,
                                            double excludeDistance) noexcept {
    LocalFogVolumeSample sample;
    const double inverseRadius = 1.0 / instance.radius;
    const Vec3d toCamera = -instance.center;
    const Vec3d rayPosU = Vec3d(Dot(toCamera, instance.axisX), Dot(toCamera, instance.axisY),
                                Dot(toCamera, instance.axisZ)) *
                          inverseRadius;
    Vec3d rayDirU = Vec3d(Dot(rayDirection, instance.axisX), Dot(rayDirection, instance.axisY),
                          Dot(rayDirection, instance.axisZ));
    const double dirLength = rayDirU.Length();
    rayDirU = rayDirU * (1.0 / dirLength);
    // 단위 구 교차(UE RayIntersectSphere — 없으면 −1)다.
    double t0 = -1.0;
    double t1 = -1.0;
    const double b = Dot(rayDirU, rayPosU);
    const double c = Dot(rayPosU, rayPosU) - 1.0;
    const double h = b * b - c;
    if (h >= 0.0) {
        const double root = platform::PlatformMath::Sqrt(h);
        t0 = -b - root;
        t1 = -b + root;
    }

    const double start = math::Max(globalStartDistance, instance.startDistance) * inverseRadius;
    const double depthU = depthDistance * inverseRadius;
    t0 = math::Min(math::Max(start, t0), depthU);
    t1 = math::Min(math::Max(start, t1), depthU);
    if (!(t0 > 0.0 || t1 > 0.0)) {
        return sample;
    }

    // 볼륨 안개 구간을 뺀다(40.5f절 LFV2 — UE TsU = max(TsU, ExcludeDistance)).
    const double excludeU = excludeDistance * inverseRadius;
    t0 = math::Max(t0, excludeU);
    t1 = math::Max(t1, excludeU);
    const double length = math::Max(0.0, math::Abs(t1 - t0));
    if (!(length > 0.0)) {
        return sample;
    }

    const Vec3d startU = rayPosU + rayDirU * t0;
    const double radial =
        LocalFogVolumeRadialOpticalDepth(startU, rayDirU, length, instance.radialExtinction);
    const double heightDepth =
        LocalFogVolumeHeightOpticalDepth(startU, rayDirU, length, instance.heightExtinction,
                                         instance.heightFalloff, instance.heightOffset);
    // 두 광학 깊이를 coverage로 합친다(UE 참조 경로).
    const double radialTransmittance = platform::PlatformMath::Exp(-radial);
    const double heightTransmittance = platform::PlatformMath::Exp(-heightDepth);
    const double combined = 1.0 - (1.0 - radialTransmittance) * (1.0 - heightTransmittance);
    const double opticalDepth = -platform::PlatformMath::Log(combined);
    const double transmittance = platform::PlatformMath::Exp(-opticalDepth * instance.radius *
                                                             LocalFogVolumeCentimeterToMeter);
    const double coverage = 1.0 - transmittance;
    const double phase =
        LocalFogVolumePhase(-instance.phaseG, Dot(rayDirection, lighting.directionalDirection));
    const Vec3d inScattering =
        LocalFogVolumeMultiply(lighting.directionalColor * phase + lighting.sky, instance.albedo) +
        instance.emissive;
    sample.luminance = inScattering * coverage;
    sample.transmittance = transmittance;
    return sample;
}

Result<void> PackLocalFogVolumeData(const LocalFogVolumeView& view,
                                    const LocalFogVolumeLighting& lighting, const Vec3d& skyColor,
                                    Array<shader::ShaderFloat4>& out) noexcept {
    out.Clear();
    const usize count =
        LocalFogVolumeHeaderFloat4Count + view.instances.Size() * LocalFogVolumeInstanceFloat4Count;
    if (auto resized = out.TryResize(count); !resized) {
        return resized;
    }

    const auto f = [](double value) noexcept { return static_cast<float>(value); };
    out[0] = shader::ShaderFloat4{
        static_cast<float>(view.tilePixelSize), static_cast<float>(view.tiles.x),
        static_cast<float>(view.tileStride), static_cast<float>(view.instances.Size())};
    out[1] = shader::ShaderFloat4{f(lighting.directionalColor.x), f(lighting.directionalColor.y),
                                  f(lighting.directionalColor.z), view.globalStartDistance};
    out[2] =
        shader::ShaderFloat4{f(lighting.directionalDirection.x), f(lighting.directionalDirection.y),
                             f(lighting.directionalDirection.z), 0.0f};
    out[3] = shader::ShaderFloat4{f(skyColor.x), f(skyColor.y), f(skyColor.z), 0.0f};
    out[4] = shader::ShaderFloat4{
        view.intoVolumetricFog ? 1.0f : 0.0f, view.maxDensityIntoVolumetricFog,
        static_cast<float>(view.tiles.y), view.volumetricFogEmissive ? 1.0f : 0.0f};
    for (usize index = 0; index < view.instances.Size(); ++index) {
        Vec4 packed[LocalFogVolumeInstanceFloat4Count];
        PackLocalFogVolumeInstance(view.instances[index], packed);
        for (uint32 slot = 0; slot < LocalFogVolumeInstanceFloat4Count; ++slot) {
            out[LocalFogVolumeHeaderFloat4Count + index * LocalFogVolumeInstanceFloat4Count +
                slot] = shader::ShaderFloat4{packed[slot].x, packed[slot].y, packed[slot].z,
                                             packed[slot].w};
        }
    }

    return Result<void>::Success();
}

LocalFogVolumeSample EvaluateLocalFogVolumes(Span<const LocalFogVolumeInstance> backToFront,
                                             const Vec3d& rayDirection, double depthDistance,
                                             double globalStartDistance,
                                             const LocalFogVolumeLighting& lighting,
                                             double excludeDistance) noexcept {
    LocalFogVolumeSample total;
    for (const LocalFogVolumeInstance& instance : backToFront) {
        const LocalFogVolumeSample sample = EvaluateLocalFogVolume(
            instance, rayDirection, depthDistance, globalStartDistance, lighting, excludeDistance);
        total.luminance = total.luminance * sample.transmittance + sample.luminance;
        total.transmittance *= sample.transmittance;
    }

    return total;
}

LocalFogVolumeMedium EvaluateLocalFogVolumeFroxelMedium(Span<const LocalFogVolumeInstance> volumes,
                                                        const Vec3d& position, double frontDistance,
                                                        double backDistance,
                                                        double globalStartDistance,
                                                        double maxDensity, bool emissive) noexcept {
    LocalFogVolumeMedium medium;
    if (!(backDistance > globalStartDistance)) {
        return medium;
    }

    const double thickness =
        math::Max(LocalFogVolumeFroxelMinThickness, backDistance - frontDistance);
    for (const LocalFogVolumeInstance& instance : volumes) {
        const double start = math::Max(globalStartDistance, instance.startDistance);
        if (backDistance < start) {
            continue;
        }

        // 시작 면이 froxel 안이면 그 뒤 몫만큼 밀도를 줄인다(UE SoftDensityScale).
        const double soft = frontDistance < start && start < backDistance
                                ? (backDistance - start) / thickness
                                : 1.0;
        const Vec3d offset = position - instance.center;
        const Vec3d unitPosition = Vec3d(Dot(offset, instance.axisX), Dot(offset, instance.axisY),
                                         Dot(offset, instance.axisZ)) *
                                   (1.0 / instance.radius);
        const double fade = math::Clamp(1.0 - unitPosition.Length(), 0.0, 1.0);
        double heightExtinction = 0.0;
        double radialExtinction = 0.0;
        if (fade > 0.0) {
            heightExtinction =
                instance.heightExtinction *
                platform::PlatformMath::Exp(-instance.heightFalloff *
                                            (unitPosition.z - instance.heightOffset));
            radialExtinction =
                instance.radialExtinction *
                platform::PlatformMath::Pow(fade, LocalFogVolumeFroxelRadialExponent);
        }

        // 두 투과율을 coverage 곱으로 합친 소멸이다(UE −log(A − A·B + B)).
        const double factorA = platform::PlatformMath::Exp(-heightExtinction);
        const double factorB = platform::PlatformMath::Exp(-radialExtinction);
        const double combined =
            math::Max(0.0, -platform::PlatformMath::Log(factorA - factorA * factorB + factorB));
        const double extinction =
            math::Min(maxDensity, combined * LocalFogVolumeCentimeterToMeter) * soft;
        medium.scattering = medium.scattering + instance.albedo * extinction;
        medium.extinction += extinction;
        if (emissive) {
            medium.emissive = medium.emissive + instance.emissive * extinction;
        }
    }

    return medium;
}

} // namespace rocks::render
