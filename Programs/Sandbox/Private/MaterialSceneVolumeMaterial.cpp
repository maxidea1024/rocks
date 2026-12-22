#include "MaterialSceneVolumeMaterial.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeightFog.h>
#include <stdio.h>
#include <string.h>

// 장면 VV(볼륨 머티리얼 voxel화 — Docs/Design/Renderer 40.5i절 VF5) 값·CPU 참조다.
namespace sandbox {

namespace {

// 해(광원 쪽 위)와 색이다.
const rocks::Vec3d SceneVvToLight(0.0, 0.0, 1.0);
constexpr double SceneVvLightLevel = 3.0;
// 균일 안개(1/cm)·색과 볼륨 안개 원평면(cm)이다.
constexpr float SceneVvFogDensity = 1.0e-4f;
const rocks::Vec3d SceneVvFogInscattering(0.02, 0.03, 0.04);
constexpr float SceneVvFogDistance = 9000.0f;
// 원본 M_VolumeConstant의 상수다.
const rocks::Vec3d SceneVvAlbedo(0.8, 0.6, 0.4);
constexpr double SceneVvExtinction = 0.002;
const rocks::Vec3d SceneVvEmissive(0.002, 0.0, 0.0);
// view 전방과 reversed-Z 근평면 장치 깊이다.
const rocks::Vec3d SceneVvForward(1.0, 0.0, 0.0);
constexpr double SceneVvNearDeviceDepth = 1.0;
// 가운데 표본 픽셀과 상자에서 먼 픽셀의 가운데 거리(px — 상자 투영 반 폭 약 23 + froxel 둘)다.
constexpr rocks::int32 SceneVvCenterPixel = 128;
constexpr rocks::int32 SceneVvFarDistance = 56;
// 대조 허용 오차(장면 Y와 같다 — 상대 5%, 절대 2e-3)와 같음 허용 오차(RGBA16Float 한 단계 안쪽)다.
constexpr double SceneVvRelativeTolerance = 0.05;
constexpr double SceneVvAbsoluteTolerance = 2.0e-3;
constexpr double SceneVvSameTolerance = 1.0e-3;

double SceneVvHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d SceneVvPixel(const VolumeMaterialSceneReadback& run, rocks::int32 x,
                          rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
    return rocks::Vec3d(SceneVvHalfAt(run.color, pixel * 4),
                        SceneVvHalfAt(run.color, pixel * 4 + 1),
                        SceneVvHalfAt(run.color, pixel * 4 + 2));
}

rocks::Vec3d SceneVvRay(const rocks::render::RenderView& view, rocks::int32 x,
                        rocks::int32 y) noexcept {
    const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneVvNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 하늘 픽셀 참조(셰이더 HeightFogShade 순서 — 지역 안개 없음): 볼륨 원평면 / cos 앞을 뺀 해석 안개
// 위에 볼륨 열(상자 매질 포함)을 얹는다.
rocks::Vec3d SceneVvExpected(const VolumeMaterialSceneReadback& run, rocks::int32 x,
                             rocks::int32 y) noexcept {
    const rocks::render::VolumetricFogView& volume = run.volumetricFog;
    const rocks::Vec3d ray = SceneVvRay(run.view, x, y);
    const double cosine = rocks::Dot(ray, SceneVvForward);
    rocks::render::HeightFogConstants constants = run.fogConstants;
    constants.exponentialFogParameters.w = static_cast<float>(rocks::math::Max(
        static_cast<double>(constants.exponentialFogParameters.w), volume.farPlane / cosine));
    const double skyDistance = run.fogConstants.fogDistances.y;
    const rocks::render::HeightFogSample analytic =
        rocks::render::EvaluateHeightFog(constants, ray * skyDistance, rocks::Vec3d());
    rocks::render::VolumetricFogVolumeBox box;
    box.center = VolumeMaterialSceneBoxCenter;
    box.halfExtent = rocks::Vec3d(VolumeMaterialSceneBoxHalf, VolumeMaterialSceneBoxHalf,
                                  VolumeMaterialSceneBoxHalf);
    box.albedo = SceneVvAlbedo;
    box.extinction = SceneVvExtinction;
    box.emissive = SceneVvEmissive;
    rocks::render::VolumetricFogColumnInputs inputs;
    inputs.cameraLocation = run.view.cameraLocation;
    inputs.rayDirection = ray;
    inputs.cosToForward = cosine;
    inputs.lightColor = VolumeMaterialSceneSun().color;
    inputs.toLight = SceneVvToLight;
    inputs.volumeBoxes = rocks::Span<const rocks::render::VolumetricFogVolumeBox>(&box, 1);
    const rocks::Vec4d column = rocks::render::EvaluateVolumetricFogColumnAtDepth(
        VolumeMaterialSceneFog(), volume, inputs, skyDistance * cosine);
    return rocks::Vec3d(column.x + analytic.color.x * column.w,
                        column.y + analytic.color.y * column.w,
                        column.z + analytic.color.z * column.w);
}

bool SceneVvNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected, double relative,
                 double absolute) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double e[3] = {expected.x, expected.y, expected.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(a[channel] - e[channel]) >
            absolute + relative * rocks::math::Abs(e[channel])) {
            return false;
        }
    }

    return true;
}

} // namespace

rocks::render::RenderLightDesc VolumeMaterialSceneSun() noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    light.direction = SceneVvToLight;
    light.tangent = rocks::Vec3d(1.0, 0.0, 0.0);
    light.color = rocks::Vec3d(SceneVvLightLevel, SceneVvLightLevel, SceneVvLightLevel);
    light.castShadows = false;
    return light;
}

rocks::render::RenderHeightFogDesc VolumeMaterialSceneFog() noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = SceneVvFogDensity;
    fog.heightFalloff[0] = 0.0f;
    fog.inscatteringColor = SceneVvFogInscattering;
    fog.volumetricFog = true;
    fog.volumetricFogDistance = SceneVvFogDistance;
    return fog;
}

rocks::render::TerrainRenderDesc
VolumeMaterialSceneTerrain(rocks::render::RenderHandle heightmap,
                           rocks::Span<const rocks::render::RenderMaterialId> materials,
                           rocks::Span<const rocks::uint8> lodToMaterial) noexcept {
    rocks::render::TerrainRenderDesc desc =
        TerrainSceneDesc(0, 0, heightmap, materials, lodToMaterial);
    const double half = static_cast<double>(TerrainSceneComponentQuads) * 0.5;
    const double scale = VolumeMaterialSceneBoxHalf / half;
    const rocks::Vec3d origin =
        VolumeMaterialSceneBoxCenter - rocks::Vec3d(half, half, 0.0) * scale;
    desc.localToWorld =
        rocks::Mat4d::Scale(rocks::Vec3d(scale, scale, scale)) * rocks::Mat4d::Translation(origin);
    desc.actorWorldPosition = origin;
    desc.localBounds.center = rocks::Vec3d(half, half, 0.0);
    desc.localBounds.extent = rocks::Vec3d(half, half, half);
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    desc.bounds.origin = VolumeMaterialSceneBoxCenter;
    desc.bounds.boxExtent = desc.localBounds.extent * scale;
    desc.bounds.sphereRadius = desc.localBounds.sphereRadius * scale;
    return desc;
}

void CheckVolumeMaterialScene(
    const VolumeMaterialSceneReadback (&runs)[VolumeMaterialSceneRunCount],
    VolumeMaterialSceneCheck check) noexcept {
    const VolumeMaterialSceneReadback& noBox = runs[0];
    const VolumeMaterialSceneReadback& box = runs[1];
    const VolumeMaterialSceneReadback& hidden = runs[2];
    const VolumeMaterialSceneReadback& terrain = runs[3];
    const bool present = noBox.present && box.present && hidden.present && terrain.present;
    check(present && box.volumetricFog.enabled, "scene VV runs read back with the volumetric fog");
    if (!present) {
        return;
    }

    // (1) 가운데 픽셀(상자를 지나는 열)이 CPU 열과 같고 상자 없는 run보다 밝다.
    const rocks::Vec3d actual = SceneVvPixel(box, SceneVvCenterPixel, SceneVvCenterPixel);
    const rocks::Vec3d expected = SceneVvExpected(box, SceneVvCenterPixel, SceneVvCenterPixel);
    const rocks::Vec3d without = SceneVvPixel(noBox, SceneVvCenterPixel, SceneVvCenterPixel);
    const bool matches =
        SceneVvNear(actual, expected, SceneVvRelativeTolerance, SceneVvAbsoluteTolerance);
    if (!matches) {
        printf("    scene VV center: (%.5f, %.5f, %.5f) expected (%.5f, %.5f, %.5f)\n", actual.x,
               actual.y, actual.z, expected.x, expected.y, expected.z);
    }

    check(matches && actual.x > without.x + SceneVvAbsoluteTolerance,
          "scene VV volume material adds its medium to the volumetric fog like the CPU column");
    // (2) 상자에서 먼 픽셀과 (3) 숨긴 상자 run, (4) 지형 run.
    rocks::uint32 farPixels = 0;
    bool farSame = true;
    bool hiddenSame = true;
    bool terrainSame = true;
    for (rocks::int32 y = 0; y < box.size.y; ++y) {
        for (rocks::int32 x = 0; x < box.size.x; ++x) {
            const rocks::Vec3d reference = SceneVvPixel(noBox, x, y);
            hiddenSame = hiddenSame && SceneVvNear(SceneVvPixel(hidden, x, y), reference, 0.0,
                                                   SceneVvSameTolerance);
            terrainSame =
                terrainSame && SceneVvNear(SceneVvPixel(terrain, x, y), SceneVvPixel(box, x, y),
                                           0.0, SceneVvSameTolerance);
            if (rocks::math::Abs(x - SceneVvCenterPixel) < SceneVvFarDistance &&
                rocks::math::Abs(y - SceneVvCenterPixel) < SceneVvFarDistance) {
                continue;
            }

            ++farPixels;
            farSame = farSame &&
                      SceneVvNear(SceneVvPixel(box, x, y), reference, 0.0, SceneVvSameTolerance);
        }
    }

    check(farPixels > 0 && farSame, "scene VV volumetric fog away from the volume is unchanged");
    check(hiddenSame, "scene VV hidden volume adds nothing");
    check(terrainSame, "scene VV volume terrain adds the same medium as the mesh box");
    printf("    scene VV: center %.4f (CPU %.4f, no box %.4f), far pixels %u\n", actual.x,
           expected.x, without.x, farPixels);
}

} // namespace sandbox
