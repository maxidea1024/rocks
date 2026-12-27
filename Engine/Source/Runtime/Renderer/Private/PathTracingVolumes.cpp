#include <Renderer/PathTracingVolumes.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/HeightFog.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/PathTracing.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VolumetricFog.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

static_assert(PathTracingVolumeRowCount == PathVolumeRows);
static_assert(RenderAtmosphereLightCount == PathVolumeDiscs);

namespace {

shader::ShaderFloat4 RowOf(double x, double y, double z, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
                                static_cast<float>(w)};
}

shader::ShaderFloat4 RowOf(const Vec3d& value, double w) noexcept {
    return RowOf(value.x, value.y, value.z, w);
}

// 안개를 볼륨 안개의 반지름 안에 채운다(13.3절 — UE PrepareFogParameters). 밀도가 있는 층이 없으면
// 거짓이다.
bool FillFog(const RenderHeightFogDesc& fog, double cameraZ, float densityClamp,
             PathTracingVolumes& out) noexcept {
    const double radius = fog.volumetricFogDistance;
    const double scale = VolumetricFogHeightFogMatchFactor * fog.volumetricFogExtinctionScale;
    if (!fog.present || !fog.volumetricFog || !HeightFogRenderedInView(fog, false) ||
        !(radius > 0.0) || !(scale > 0.0)) {
        return false;
    }

    double density[2] = {};
    double height[2] = {};
    double falloff[2] = {};
    double bottom = 0.0;
    double top = 0.0;
    bool found = false;
    for (uint32 layer = 0; layer < 2; ++layer) {
        density[layer] = math::Max(scale * fog.density[layer], 0.0);
        height[layer] = fog.height[layer] - cameraZ;
        falloff[layer] =
            math::Max(static_cast<double>(fog.heightFalloff[layer]), PathTracingFogMinFalloff);
        if (!(density[layer] > 0.0)) {
            continue;
        }

        const double thinning = platform::PlatformMath::Log2(
            math::Max(density[layer] / PathTracingFogDensityFloor, 1.0));
        const double lowest = height[layer] - radius;
        const double highest = height[layer] + math::Min(radius, thinning / falloff[layer]);
        bottom = found ? math::Min(bottom, lowest) : lowest;
        top = found ? math::Max(top, highest) : highest;
        found = true;
    }

    if (!found) {
        return false;
    }

    out.rows[PathVolumeFogRow] = RowOf(density[0], density[1], height[0], height[1]);
    out.rows[PathVolumeFogRow + 1] =
        RowOf(falloff[0], falloff[1],
              platform::PlatformMath::Log2(math::Max(static_cast<double>(densityClamp), 1.0)),
              fog.volumetricFogScatteringDistribution);
    out.rows[PathVolumeFogRow + 2] = RowOf(fog.volumetricFogAlbedo, radius * radius);
    out.rows[PathVolumeFogRow + 3] = RowOf(bottom, top, 0.0, 0.0);
    return true;
}

void FillAtmosphere(const RenderSkyAtmosphereDesc& air, const Vec3d& cameraLocation,
                    PathTracingVolumes& out) noexcept {
    const Vec3d camera = cameraLocation * SkyKilometersPerCentimeter - air.planetCenterKm;
    const double radius = air.bottomRadiusKm;
    const double top = air.topRadiusKm;
    const double distance = camera.Length();
    // float로는 반지름끼리의 차가 0.5 m 단위로 뭉개진다. 제곱의 차를 여기서 구해 넘긴다.
    const double cameraTerm = (distance - radius) * (distance + radius);
    shader::ShaderFloat4* const rows = &out.rows[PathVolumeAtmosphereRow];
    rows[0] = RowOf(camera, cameraTerm);
    rows[1] = RowOf(radius, (top - radius) * (top + radius), air.miePhaseG, 0.0);
    rows[2] = RowOf(air.rayleighScattering, -air.rayleighDensityExpScale);
    rows[3] = RowOf(air.mieScattering, -air.mieDensityExpScale);
    rows[4] = RowOf(air.mieExtinction, 0.0);
    rows[5] = RowOf(air.absorptionExtinction, air.absorptionDensity0LayerWidth);
    rows[6] = RowOf(air.absorptionDensity0LinearTerm, air.absorptionDensity0ConstantTerm,
                    air.absorptionDensity1LinearTerm, air.absorptionDensity1ConstantTerm);
    rows[7] = RowOf(air.groundAlbedo, 0.0);
}

// 대기 광원의 원반이다. 없는 광원은 어느 방향과도 맞지 않는 코사인(2)을 둔다.
void FillDiscs(const RenderLightTable& lights, PathTracingVolumes& out) noexcept {
    for (uint32 index = 0; index < PathVolumeDiscs; ++index) {
        const SkyAtmosphereLight light = MakeSkyAtmosphereLight(lights.AtmosphereLight(index));
        shader::ShaderFloat4* const rows = &out.rows[PathVolumeDiscRow + 2 * index];
        rows[0] = RowOf(light.direction, light.present ? light.cosHalfApex : 2.0);
        rows[1] =
            RowOf(ComponentMin(light.diskLuminance, Vec3d::Splat(SkyMaxLightDiskLuminance)), 0.0);
    }
}

} // namespace

PathTracingVolumes MakePathTracingVolumes(const RenderLightTable& lights,
                                          const Vec3d& cameraLocation,
                                          const PathTracingSettings& settings) noexcept {
    PathTracingVolumes volumes;
    volumes.fog = FillFog(lights.HeightFog(), cameraLocation.z, settings.fogDensityClamp, volumes);
    const RenderSkyAtmosphereDesc& air = lights.SkyAtmosphere();
    volumes.atmosphere = air.present && settings.referenceAtmosphere;
    if (volumes.atmosphere) {
        FillAtmosphere(air, cameraLocation, volumes);
        FillDiscs(lights, volumes);
    }

    return volumes;
}

void SetPathTracingVoxelGrid(const HeterogeneousVolumeVoxelGrid& grid, const Vec3d& cameraLocation,
                             PathTracingVolumes& volumes) noexcept {
    volumes.heterogeneous = !grid.IsEmpty();
    if (!volumes.heterogeneous) {
        return;
    }

    const IntVec3& cells = grid.topResolution;
    shader::ShaderFloat4* const rows = &volumes.rows[PathVolumeGridRow];
    rows[0] = RowOf(grid.boundsMin - cameraLocation, grid.options.indirection ? 1.0 : 0.0);
    rows[1] = RowOf(grid.boundsMax - grid.boundsMin, 0.0);
    rows[2] = RowOf(cells.x, cells.y, cells.z, 0.0);
}

} // namespace rocks::render
