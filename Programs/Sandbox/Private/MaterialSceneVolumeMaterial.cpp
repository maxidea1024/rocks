#include "MaterialSceneVolumeMaterial.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/UniquePtr.h>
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
// 원본 M_VolumeParticle: albedo = 입자 색, 소멸 = 입자 색 알파 × 이 값, 발광 = (0, 0, UV0.x × 이
// 값)이다.
constexpr double SceneVvParticleExtinction = 0.002;
constexpr double SceneVvParticleEmissive = 0.002;

// sprite 입자 하나다. 짧은 변의 절반이 구의 반지름이다. 구의 표면은 froxel 중심에서 반지름의 2%
// 넘게 떨어져 있어, 어느 froxel이 안인지가 반올림에 흔들리지 않는다.
struct SceneVvSprite {
    rocks::Vec3d center;
    rocks::Vec2 size;
    float rotation = 0.0f;
    rocks::Vec4 color;

    double Radius() const noexcept {
        return static_cast<double>(rocks::math::Min(size.x, size.y)) * 0.5;
    }
};

const SceneVvSprite SceneVvSprites[] = {{VolumeMaterialSceneBoxCenter, rocks::Vec2(940.0f, 1100.0f),
                                         0.0f, rocks::Vec4(0.8f, 0.6f, 0.4f, 0.5f)},
                                        {rocks::Vec3d(3000.0, 1300.0, 500.0),
                                         rocks::Vec2(1300.0f, 1020.0f), 30.0f,
                                         rocks::Vec4(0.3f, 0.9f, 0.5f, 1.0f)}};
constexpr rocks::uint32 SceneVvSpriteCount = sizeof(SceneVvSprites) / sizeof(SceneVvSprites[0]);
// sprite 둘의 구를 담는 물체 상자다.
const rocks::Vec3d SceneVvSpriteBoundsCenter(2570.0, 670.0, 270.0);
const rocks::Vec3d SceneVvSpriteBoundsExtent(940.0, 1140.0, 740.0);
// 입자 하나의 float 값이다: 위치 셋, 색 넷, 크기 둘, 회전 하나.
constexpr rocks::uint32 SceneVvSpriteFloatCount = 10;
// 첫 sprite의 중심 왼쪽·오른쪽 froxel 열의 픽셀이다.
constexpr rocks::int32 SceneVvLeftPixel = 120;
constexpr rocks::int32 SceneVvRightPixel = 135;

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

// 화면 위치(픽셀 중심은 정수 + 0.5)를 지나는 단위 광선이다.
rocks::Vec3d SceneVvRay(const rocks::render::RenderView& view, double x, double y) noexcept {
    const double ndcX = x / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - y / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneVvNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 하늘 픽셀에서 볼륨 열 위에 얹는 해석 안개(셰이더 HeightFogShade 순서 — 지역 안개 없음): 볼륨
// 원평면 / cos 앞을 뺀다.
rocks::Vec3d SceneVvWithFog(const VolumeMaterialSceneReadback& run, const rocks::Vec3d& ray,
                            const rocks::Vec4d& column) noexcept {
    rocks::render::HeightFogConstants constants = run.fogConstants;
    constants.exponentialFogParameters.w = static_cast<float>(
        rocks::math::Max(static_cast<double>(constants.exponentialFogParameters.w),
                         run.volumetricFog.farPlane / rocks::Dot(ray, SceneVvForward)));
    const double skyDistance = run.fogConstants.fogDistances.y;
    const rocks::render::HeightFogSample analytic =
        rocks::render::EvaluateHeightFog(constants, ray * skyDistance, rocks::Vec3d());
    return rocks::Vec3d(column.x + analytic.color.x * column.w,
                        column.y + analytic.color.y * column.w,
                        column.z + analytic.color.z * column.w);
}

rocks::render::VolumetricFogColumnInputs SceneVvColumn(const VolumeMaterialSceneReadback& run,
                                                       const rocks::Vec3d& ray) noexcept {
    rocks::render::VolumetricFogColumnInputs inputs;
    inputs.cameraLocation = run.view.cameraLocation;
    inputs.rayDirection = ray;
    inputs.cosToForward = rocks::Dot(ray, SceneVvForward);
    inputs.lightColor = VolumeMaterialSceneSun().color;
    inputs.toLight = SceneVvToLight;
    return inputs;
}

// 매질을 채운 상자를 지나는 가운데 픽셀의 참조다.
rocks::Vec3d SceneVvExpectedBox(const VolumeMaterialSceneReadback& run, const rocks::Vec3d& albedo,
                                double extinction, const rocks::Vec3d& emissive) noexcept {
    const double pixel = SceneVvCenterPixel + 0.5;
    const rocks::Vec3d ray = SceneVvRay(run.view, pixel, pixel);
    rocks::render::VolumetricFogVolumeBox box;
    box.center = VolumeMaterialSceneBoxCenter;
    box.halfExtent = rocks::Vec3d(VolumeMaterialSceneBoxHalf, VolumeMaterialSceneBoxHalf,
                                  VolumeMaterialSceneBoxHalf);
    box.albedo = albedo;
    box.extinction = extinction;
    box.emissive = emissive;
    rocks::render::VolumetricFogColumnInputs inputs = SceneVvColumn(run, ray);
    inputs.volumeBoxes = rocks::Span<const rocks::render::VolumetricFogVolumeBox>(&box, 1);
    return SceneVvWithFog(run, ray,
                          rocks::render::EvaluateVolumetricFogColumn(VolumeMaterialSceneFog(),
                                                                     run.volumetricFog, inputs));
}

// 구 둘을 채운 격자의 열 중심마다의 볼륨 열이다. uvX는 sprite 전체에 준 UV0.x다.
struct SceneVvSpriteGrid {
    static constexpr rocks::int32 MaxCells = 64;

    SceneVvSpriteGrid(const VolumeMaterialSceneReadback& run, double uvX) noexcept
        : cells(run.volumetricFog.grid.x, run.volumetricFog.grid.y),
          cellPixels(run.volumetricFog.pixelSize) {
        if (cells.x > MaxCells || cells.y > MaxCells) {
            cells = rocks::IntVec2(0, 0);
        }

        rocks::render::VolumetricFogVolumeSphere spheres[SceneVvSpriteCount];
        for (rocks::uint32 index = 0; index < SceneVvSpriteCount; ++index) {
            const SceneVvSprite& sprite = SceneVvSprites[index];
            spheres[index].center = sprite.center;
            spheres[index].radius = sprite.Radius();
            spheres[index].albedo = particle_scene::Rgb(sprite.color);
            spheres[index].extinction =
                static_cast<double>(sprite.color.w) * SceneVvParticleExtinction;
            spheres[index].emissive = rocks::Vec3d(0.0, 0.0, uvX * SceneVvParticleEmissive);
        }

        for (rocks::int32 y = 0; y < cells.y; ++y) {
            for (rocks::int32 x = 0; x < cells.x; ++x) {
                rocks::render::VolumetricFogColumnInputs inputs = SceneVvColumn(
                    run, SceneVvRay(run.view, (x + 0.5) * cellPixels, (y + 0.5) * cellPixels));
                inputs.volumeSpheres = spheres;
                columns[y][x] = rocks::render::EvaluateVolumetricFogColumn(
                    VolumeMaterialSceneFog(), run.volumetricFog, inputs);
            }
        }
    }

    // 이웃 열 넷의 이중 선형 보간이다(셰이더의 적분 볼륨 표본 — 하늘은 마지막 slice).
    rocks::Vec4d At(double x, double y) const noexcept {
        const double column = x / cellPixels - 0.5;
        const double row = y / cellPixels - 0.5;
        const double baseX = rocks::math::Floor(column);
        const double baseY = rocks::math::Floor(row);
        const auto cell = [&](rocks::int32 stepX, rocks::int32 stepY) noexcept {
            const rocks::int32 cellX = static_cast<rocks::int32>(baseX) + stepX;
            const rocks::int32 cellY = static_cast<rocks::int32>(baseY) + stepY;
            return columns[rocks::math::Clamp(cellY, 0, cells.y - 1)]
                          [rocks::math::Clamp(cellX, 0, cells.x - 1)];
        };
        const rocks::Vec4d top = cell(0, 0) + (cell(1, 0) - cell(0, 0)) * (column - baseX);
        const rocks::Vec4d bottom = cell(0, 1) + (cell(1, 1) - cell(0, 1)) * (column - baseX);
        return top + (bottom - top) * (row - baseY);
    }

    rocks::IntVec2 cells;
    double cellPixels = 1.0;
    rocks::Vec4d columns[MaxCells][MaxCells];
};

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

bool VolumeMaterialSceneUsesParticles(VolumeMaterialSceneMode mode) noexcept {
    return mode == VolumeMaterialSceneMode::Sprites ||
           mode == VolumeMaterialSceneMode::MeshParticle;
}

rocks::render::RenderInstanceDesc
VolumeMaterialSceneParticleObject(VolumeMaterialSceneMode mode) noexcept {
    const bool sprites = mode == VolumeMaterialSceneMode::Sprites;
    const rocks::Vec3d center = sprites ? SceneVvSpriteBoundsCenter : VolumeMaterialSceneBoxCenter;
    rocks::render::RenderInstanceDesc desc;
    desc.kind = rocks::render::RenderInstanceKind::Particles;
    desc.localToWorld = rocks::Mat4d::Translation(center);
    desc.actorWorldPosition = center;
    desc.localBounds.extent =
        sprites ? SceneVvSpriteBoundsExtent
                : rocks::Vec3d(VolumeMaterialSceneBoxHalf, VolumeMaterialSceneBoxHalf,
                               VolumeMaterialSceneBoxHalf);
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    desc.flags = rocks::render::RenderInstanceVisible;
    return desc;
}

bool BuildVolumeMaterialSceneParticles(VolumeMaterialSceneMode mode,
                                       rocks::render::RenderInstanceId object,
                                       rocks::render::RenderMaterialId material,
                                       rocks::render::RenderMeshId mesh,
                                       ParticleSceneFrame& frame) noexcept {
    const bool sprites = mode == VolumeMaterialSceneMode::Sprites;
    const rocks::uint32 count = sprites ? SceneVvSpriteCount : 1;
    if (!frame.values.TryResize(static_cast<rocks::usize>(count) * SceneVvSpriteFloatCount)) {
        return false;
    }

    rocks::render::RenderParticleBatch batch;
    batch.object = object;
    batch.castShadow = false;
    batch.count = count;
    batch.floatStride = count;
    if (sprites) {
        for (rocks::uint32 index = 0; index < count; ++index) {
            const SceneVvSprite& sprite = SceneVvSprites[index];
            const rocks::Vec3 position =
                particle_scene::ToFloat(sprite.center - SceneVvSpriteBoundsCenter);
            const float values[SceneVvSpriteFloatCount] = {
                position.x,     position.y,     position.z,    sprite.color.x, sprite.color.y,
                sprite.color.z, sprite.color.w, sprite.size.x, sprite.size.y,  sprite.rotation};
            for (rocks::uint32 component = 0; component < SceneVvSpriteFloatCount; ++component) {
                frame.values[component * count + index] = values[component];
            }
        }

        using Attribute = rocks::render::RenderSpriteAttribute;
        batch.material = material;
        batch.attributes.Bind(Attribute::Position, 0);
        batch.attributes.Bind(Attribute::Color, 3);
        batch.attributes.Bind(Attribute::Size, 7);
        batch.attributes.Bind(Attribute::Rotation, 9);
        batch.sprite.worldOrigin = SceneVvSpriteBoundsCenter;
        // 화면과 나란한 사각형이라 구를 자른 원을 모두 덮는다.
        batch.sprite.facing = rocks::render::RenderSpriteFacing::FaceCameraPlane;
        return frame.batches.TryPushBack(batch).IsOk();
    }

    // 메시 입자의 모양과 값은 결과에 영향이 없다. 물체 상자가 매질의 모양이다.
    MeshSceneBatch* const data = frame.AddMesh();
    if (data == nullptr) {
        return false;
    }

    for (float& value : frame.values) {
        value = 0.0f;
    }

    data->sections[0][0].material = material;
    data->lods[0].mesh = mesh;
    data->lods[0].sections =
        rocks::Span<const rocks::render::RenderMeshParticleSection>(data->sections[0], 1);
    data->mesh.lods = rocks::Span<const rocks::render::RenderMeshParticleLod>(data->lods, 1);
    data->mesh.attributes.Bind(rocks::render::RenderMeshParticleAttribute::Position, 0);
    data->mesh.settings.worldOrigin = VolumeMaterialSceneBoxCenter;
    batch.shape = rocks::render::RenderParticleShape::Mesh;
    batch.mesh = &data->mesh;
    return frame.batches.TryPushBack(batch).IsOk();
}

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

namespace {

// (4) sprite run이다. 빨강·초록은 발광이 없어 화면 전체가 CPU 격자와 같고, 파랑은 UV0.x 0과 1
// 사이다.
void CheckSceneVvSprites(const VolumeMaterialSceneReadback& run,
                         VolumeMaterialSceneCheck check) noexcept {
    // 격자는 스택에 두기에 크다.
    auto dark = rocks::UniquePtr<SceneVvSpriteGrid>::TryMake(run.color.GetAllocator(), run, 0.0);
    auto lit = rocks::UniquePtr<SceneVvSpriteGrid>::TryMake(run.color.GetAllocator(), run, 1.0);
    const bool ready = dark.IsOk() && lit.IsOk() && dark.Value()->cells.x > 0;
    check(ready, "scene VV builds the CPU grid of the sprite spheres");
    if (!ready) {
        return;
    }

    rocks::uint32 covered = 0;
    rocks::uint32 wrong = 0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const double pixelX = x + 0.5;
            const double pixelY = y + 0.5;
            const rocks::Vec3d ray = SceneVvRay(run.view, pixelX, pixelY);
            const rocks::Vec4d column = dark.Value()->At(pixelX, pixelY);
            const rocks::Vec3d low = SceneVvWithFog(run, ray, column);
            const rocks::Vec3d high = SceneVvWithFog(run, ray, lit.Value()->At(pixelX, pixelY));
            const rocks::Vec3d actual = SceneVvPixel(run, x, y);
            const double slack = SceneVvAbsoluteTolerance + SceneVvRelativeTolerance * high.z;
            const bool matches =
                SceneVvNear(rocks::Vec3d(actual.x, actual.y, 0.0), rocks::Vec3d(low.x, low.y, 0.0),
                            SceneVvRelativeTolerance, SceneVvAbsoluteTolerance) &&
                actual.z >= low.z - slack && actual.z <= high.z + slack;
            // 구를 지나는 열은 발광이 있어 두 격자의 파랑이 다르다.
            covered += high.z - low.z > SceneVvAbsoluteTolerance ? 1u : 0u;
            if (!matches && wrong++ == 0) {
                printf("    scene VV sprites pixel (%d, %d): (%.5f, %.5f, %.5f) expected "
                       "(%.5f, %.5f, %.5f..%.5f)\n",
                       x, y, actual.x, actual.y, actual.z, low.x, low.y, low.z, high.z);
            }
        }
    }

    const double left = SceneVvPixel(run, SceneVvLeftPixel, SceneVvLeftPixel).z;
    const double right = SceneVvPixel(run, SceneVvRightPixel, SceneVvLeftPixel).z;
    printf("    scene VV sprites: covered %u, wrong %u, blue left %.4f right %.4f\n", covered,
           wrong, left, right);
    check(covered > 0 && wrong == 0,
          "scene VV sprite particles fill their spheres like the CPU grid");
    check(right > left + SceneVvAbsoluteTolerance,
          "scene VV sprite particles evaluate the material with the sprite UV");
}

} // namespace

void CheckVolumeMaterialScene(
    const VolumeMaterialSceneReadback (&runs)[VolumeMaterialSceneRunCount],
    VolumeMaterialSceneCheck check) noexcept {
    const VolumeMaterialSceneReadback& noBox = runs[0];
    const VolumeMaterialSceneReadback& box = runs[1];
    const VolumeMaterialSceneReadback& hidden = runs[2];
    const VolumeMaterialSceneReadback& sprites = runs[3];
    const VolumeMaterialSceneReadback& meshParticle = runs[4];
    const VolumeMaterialSceneReadback& terrain = runs[5];
    bool present = box.volumetricFog.enabled;
    for (const VolumeMaterialSceneReadback& run : runs) {
        present = present && run.present;
    }

    check(present, "scene VV runs read back with the volumetric fog");
    if (!present) {
        return;
    }

    // (1) 가운데 픽셀(상자를 지나는 열)이 CPU 열과 같고 상자 없는 run보다 밝다.
    const rocks::Vec3d actual = SceneVvPixel(box, SceneVvCenterPixel, SceneVvCenterPixel);
    const rocks::Vec3d expected =
        SceneVvExpectedBox(box, SceneVvAlbedo, SceneVvExtinction, SceneVvEmissive);
    const rocks::Vec3d without = SceneVvPixel(noBox, SceneVvCenterPixel, SceneVvCenterPixel);
    const bool matches =
        SceneVvNear(actual, expected, SceneVvRelativeTolerance, SceneVvAbsoluteTolerance);
    if (!matches) {
        printf("    scene VV center: (%.5f, %.5f, %.5f) expected (%.5f, %.5f, %.5f)\n", actual.x,
               actual.y, actual.z, expected.x, expected.y, expected.z);
    }

    check(matches && actual.x > without.x + SceneVvAbsoluteTolerance,
          "scene VV volume material adds its medium to the volumetric fog like the CPU column");
    // (2) 상자에서 먼 픽셀과 (3) 숨긴 상자 run, (6) 지형 run.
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
    CheckSceneVvSprites(sprites, check);
    // (5) 메시 입자는 입자 값이 기본값(색 1, UV 0)인 매질로 물체 상자를 채운다.
    const rocks::Vec3d particle =
        SceneVvPixel(meshParticle, SceneVvCenterPixel, SceneVvCenterPixel);
    const rocks::Vec3d particleExpected = SceneVvExpectedBox(
        meshParticle, rocks::Vec3d(1.0, 1.0, 1.0), SceneVvParticleExtinction, rocks::Vec3d());
    printf("    scene VV mesh particle: center (%.4f, %.4f, %.4f) CPU (%.4f, %.4f, %.4f)\n",
           particle.x, particle.y, particle.z, particleExpected.x, particleExpected.y,
           particleExpected.z);
    check(
        SceneVvNear(particle, particleExpected, SceneVvRelativeTolerance, SceneVvAbsoluteTolerance),
        "scene VV mesh particles fill the bounds of their object");
}

} // namespace sandbox
