#include "MaterialSceneBakedTranslucency.h"

#include "MaterialSceneSpecifiedCapture.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace material_scene_baked_translucency_cpp {

using Frame = BakedTranslucencyFrame;
using Plate = VolumeLightmapScenePlate;
using Surface = BakedTranslucencySurface;

constexpr const char* SurfaceNames[] = {"opaque",
                                        "volumetric nondirectional",
                                        "volumetric directional",
                                        "surface volume",
                                        "per vertex nondirectional",
                                        "per vertex directional",
                                        "surface per pixel",
                                        "water"};
static_assert(sizeof(SurfaceNames) / sizeof(SurfaceNames[0]) == BakedTranslucencySurfaceCount,
              "SurfaceNames lists every surface");

// M_LitConstant 원본의 확산(base color × (1 − metallic))과 발광이다.
constexpr Vec3d OpaqueDiffuse(0.6, 0.375, 0.225);
constexpr double OpaqueEmissive = 0.01;
// 시험 투명 머티리얼의 base color 0.6 × opacity 0.5다.
constexpr double TranslucentGain = 0.3;

// 정적 그림자 값의 표본 오차에 half 장면 색의 오차를 더한 허용 오차다.
constexpr double GainTolerance = 0.03;
constexpr double IrradianceTolerance = 0.015;
constexpr double SkyTolerance = 0.02;
constexpr double SunTolerance = 0.015;
constexpr double KeptTolerance = 0.002;
// 반사가 약해 판 전체의 평균으로 견준다. Deferred 투명도 화소 셰이더에서 섞으므로 두 경로가 같다.
constexpr double MixTolerance = 0.03;
// 가림이 이만큼은 어둡게 해야, 배율이 이만큼은 1에서 벗어나야 대조에 뜻이 있다.
constexpr double MinimumShadowing = 0.1;
constexpr double MinimumMixChange = 0.1;

Vec3d PixelAt(const Array<uint8>& image, usize pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

Vec3d Multiply(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

Vec3d Divide(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x / right.x, left.y / right.y, left.z / right.z);
}

double RelativeError(const Vec3d& value, const Vec3d& expected) noexcept {
    return (Divide(value, expected) - Vec3d(1.0, 1.0, 1.0)).MaxAbsComponent();
}

double Luminance(const Vec3d& color) noexcept {
    return static_cast<double>(LinearColor(static_cast<float>(color.x), static_cast<float>(color.y),
                                           static_cast<float>(color.z), 1.0f)
                                   .Luminance());
}

bool IsVolumeLit(Surface surface) noexcept {
    return surface != Surface::Opaque && surface != Surface::SurfacePerPixel &&
           surface != Surface::Water;
}

bool IgnoresNormal(Surface surface) noexcept {
    return surface == Surface::VolumetricNonDirectional ||
           surface == Surface::PerVertexNonDirectional;
}

uint32 BandCount(Surface surface) noexcept {
    if (IgnoresNormal(surface)) {
        return 1;
    }

    return surface == Surface::VolumetricDirectional || surface == Surface::PerVertexDirectional
               ? 2u
               : 3u;
}

} // namespace material_scene_baked_translucency_cpp

VolumeLightmapSceneFrame BakedTranslucencyLighting(BakedTranslucencyFrame frame) noexcept {
    switch (frame) {
    case BakedTranslucencyFrame::SkyBaked:
        return VolumeLightmapSceneFrame::SkyBaked;
    case BakedTranslucencyFrame::SkyDynamic:
        return VolumeLightmapSceneFrame::SkyDynamic;
    case BakedTranslucencyFrame::SkyOccluded:
    case BakedTranslucencyFrame::SkyMixed:
        return VolumeLightmapSceneFrame::SkyHighQuality;
    case BakedTranslucencyFrame::SunFull:
        return VolumeLightmapSceneFrame::SunFull;
    case BakedTranslucencyFrame::SunMasked:
        return VolumeLightmapSceneFrame::SunMasked;
    default:
        return VolumeLightmapSceneFrame::On;
    }
}

render::ViewDesc MakeBakedTranslucencyView(render::RenderPath path,
                                           BakedTranslucencyFrame frame) noexcept {
    render::ViewDesc desc =
        MakeVolumeLightmapSceneView(path, BakedTranslucencyLighting(frame), Vec3d(0.0, 0.0, 0.0));
    desc.reflectionMixingSettings.enabled = frame == BakedTranslucencyFrame::SkyMixed;
    desc.post.propagateAlpha = frame == BakedTranslucencyFrame::Holdout;
    return desc;
}

void CheckBakedTranslucencyScene(const Array<Array<uint8>>& images,
                                 const VolumeLightmapSceneVolume& volume,
                                 const BakedTranslucencySceneTraits& traits,
                                 DecalCheck check) noexcept {
    using namespace material_scene_baked_translucency_cpp;
    const VolumeLightmapView baked = volume.View();
    const Vec3d skyIrradiance = VolumeLightmapSceneSkyIrradiance();
    const Vec3d emissive(OpaqueEmissive, OpaqueEmissive, OpaqueEmissive);
    for (uint32 index = 1; index < BakedTranslucencySurfaceCount; ++index) {
        const Surface surface = static_cast<Surface>(index);
        const bool isWater = surface == Surface::Water;
        const auto at = [&images](Surface drawn, Frame frame, usize pixel) noexcept {
            return PixelAt(images[static_cast<usize>(drawn) * BakedTranslucencyFrameCount +
                                  static_cast<usize>(frame)],
                           pixel);
        };
        // 볼륨 조명 투명은 Deferred에서만 반투명 조명 볼륨을 읽는다. Forward+는 TranslucentPass다.
        const bool readsVolumeLight = traits.deferred && IsVolumeLit(surface);
        const bool hasPolicy = isWater || readsVolumeLight || traits.fitsTranslucentPolicy;
        // 구운 가림을 읽지 않는 view는 태양을 주입할 때도 곱하지 않는다(광원 규칙이 view마다
        // 하나다).
        const bool readsSunShadow = hasPolicy && traits.readsMasks;
        double gainError = 0.0;
        double irradianceError = 0.0;
        double unlit = 0.0;
        double skyError = 0.0;
        double sunError = 0.0;
        double darkest = 1.0;
        double lightmapDarkest = 1.0;
        double kept = 0.0;
        double mixed = 0.0;
        double expectedMixed = 0.0;
        double reflected = 0.0;
        for (uint32 plateIndex = 0; plateIndex < VolumeLightmapScenePlateCount; ++plateIndex) {
            const Plate plate = static_cast<Plate>(plateIndex);
            const VolumeLightmapScenePixels area = VolumeLightmapScenePlatePixels(plate);
            for (int32 y = area.first.y; y < area.last.y; ++y) {
                for (int32 x = area.first.x; x < area.last.x; ++x) {
                    const usize pixel =
                        static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
                        static_cast<usize>(x);
                    const Vec3d position = VolumeLightmapScenePlatePoint(plate, IntVec2(x, y));
                    const VolumeLightmapSample sample = SampleVolumeLightmap(baked, position);
                    const bool isLightmapped = plate == Plate::Lightmapped;
                    const Vec3d opaqueBaked = at(Surface::Opaque, Frame::Baked, pixel);
                    const Vec3d irradiance =
                        isLightmapped ? Divide(opaqueBaked - emissive, OpaqueDiffuse)
                                      : VolumeLightmapSceneIrradiance(sample, BandCount(surface));

                    const Vec3d value = at(surface, Frame::Baked, pixel);
                    const Vec3d skyBase = at(surface, Frame::SkyBaked, pixel);
                    const Vec3d dynamic = at(surface, Frame::SkyDynamic, pixel) - skyBase;
                    // 화소의 조도에 곱하는 배율이다.
                    const Vec3d gain = Divide(dynamic, skyIrradiance);
                    if (!isWater) {
                        gainError = math::Max(
                            gainError, RelativeError(gain, Vec3d(TranslucentGain, TranslucentGain,
                                                                 TranslucentGain)));
                    }

                    if (hasPolicy) {
                        irradianceError = math::Max(
                            irradianceError, RelativeError(value, Multiply(gain, irradiance)));
                    } else {
                        unlit = math::Max(unlit, value.MaxAbsComponent());
                    }

                    // 이 형식의 라이트맵은 하늘 가림 없이 구웠다(장면 VL의 atlas).
                    double skyRatio = 1.0;
                    if (hasPolicy && !isLightmapped) {
                        skyRatio =
                            VolumeLightmapSceneSkyRatio(sample, traits.sky, IgnoresNormal(surface));
                    }

                    const Vec3d occluded = at(surface, Frame::SkyOccluded, pixel);
                    skyError =
                        math::Max(skyError, RelativeError(occluded - skyBase, dynamic * skyRatio));

                    const Vec3d sun = at(surface, Frame::SunFull, pixel) - value;
                    double sunRatio = 1.0;
                    if (readsSunShadow && readsVolumeLight) {
                        // 주입한 태양의 가림은 물체의 표지나 라이트맵과 상관없다.
                        sunRatio = static_cast<double>(sample.directionalLightShadowing);
                    } else if (readsSunShadow && isLightmapped) {
                        const Vec3d opaqueSun =
                            at(Surface::Opaque, Frame::SunFull, pixel) - opaqueBaked;
                        sunRatio = (at(Surface::Opaque, Frame::SunMasked, pixel) - opaqueBaked).x /
                                   opaqueSun.x;
                    } else if (readsSunShadow) {
                        // 표지 없는 판에는 preshadow가 없어 볼륨의 가림이 그대로 보인다.
                        sunRatio = static_cast<double>(sample.directionalLightShadowing);
                    }

                    const Vec3d masked = at(surface, Frame::SunMasked, pixel) - value;
                    sunError = math::Max(sunError,
                                         (Divide(masked, sun) - Vec3d(sunRatio, sunRatio, sunRatio))
                                             .MaxAbsComponent());
                    darkest = math::Min(darkest, sunRatio);
                    if (isLightmapped) {
                        lightmapDarkest = math::Min(lightmapDarkest, sunRatio);
                    }

                    if (plate != Plate::Unmarked) {
                        // 구운 조명을 받지 않는 표면은 0이라 비율로 견줄 수 없다.
                        const Vec3d held = at(surface, Frame::Holdout, pixel);
                        kept = math::Max(kept, hasPolicy ? RelativeError(held, value)
                                                         : (held - value).MaxAbsComponent());
                    }

                    // 섞지 않은 하늘 반사는 SkyBaked에서 구운 빛을 뺀 값이다.
                    const Vec3d reflection = skyBase - value;
                    const double weight =
                        (Luminance(irradiance) + Luminance(skyIrradiance) * skyRatio) /
                        VolumeLightmapSceneSkyBrightness();
                    reflected += reflection.x;
                    expectedMixed += reflection.x * weight;
                    mixed += (at(surface, Frame::SkyMixed, pixel) - occluded + reflection).x;
                }
            }
        }

        const double mixWeight = mixed / reflected;
        const double expectedWeight = expectedMixed / reflected;
        printf("    scene BT %s: gain %.5f, irradiance %.5f, unlit %.5f, sky %.5f, sun %.5f "
               "(darkest %.4f), holdout %.5f, reflection weight %.4f, reference %.4f\n",
               SurfaceNames[index], gainError, irradianceError, unlit, skyError, sunError, darkest,
               kept, mixWeight, expectedWeight);
        check(gainError <= GainTolerance,
              "scene BT dynamic sky light is added once with the material diffuse");
        check(irradianceError <= IrradianceTolerance && unlit <= KeptTolerance,
              "scene BT surface receives the baked irradiance with the bands of its mode");
        check(skyError <= SkyTolerance,
              "scene BT stationary sky light is multiplied by the occlusion once");
        check(sunError <= SunTolerance,
              "scene BT stationary sun is multiplied by its baked shadow");
        if (readsSunShadow) {
            check(darkest <= 1.0 - MinimumShadowing && lightmapDarkest <= 1.0 - MinimumShadowing,
                  "scene BT covers shadowed parts of the sun on the lightmapped and other plates");
        }

        if (!isWater) {
            check(kept <= KeptTolerance,
                  "scene BT surfaces beside a holdout keep their baked lighting");
        }

        // 반사를 갖는 방식만이다. 물의 반사는 roughness가 섞기 구간보다 낮다.
        const bool hasReflection =
            surface == Surface::SurfacePerPixel || surface == Surface::SurfaceVolume;
        if (hasReflection && hasPolicy) {
            check(math::Abs(expectedWeight - 1.0) >= MinimumMixChange &&
                      math::Abs(mixWeight / expectedWeight - 1.0) <= MixTolerance,
                  "scene BT sky reflection is mixed with the baked irradiance");
        }
    }
}

} // namespace sandbox
