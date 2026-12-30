#include "MaterialSceneToon.h"

#include "ForwardLightingReference.h"
#include "MaterialSceneMsaa.h"
#include "ToonShadingReference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Renderer/ToonProfileAtlas.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr double WallDistance = 320.0;
// 화각 90°에서 벽 앞면이 화면을 가득 채우는 반변이다.
constexpr Vec3d WallHalf(10.0, WallDistance, WallDistance);
constexpr double CubeMeshHalf = 50.0;

// 그림자 광원 방향(광원 쪽)과 상자다. 상자는 벽의 (0, ShadowCenterZ) 앞 OccluderOffset에 있다. 그
// 방향의 N·L은 0.555라 ramp 자리가 0.777이고, 빗금 두 진하기를 곱하면 0.466과 0.155다. 셋 다
// 계단의 평평한 자리다.
constexpr Vec3d ShadowLightDirection(-1.0, 0.0, 1.5);
constexpr double ShadowCenterZ = -150.0;
constexpr double OccluderOffset = 120.0;
constexpr double OccluderHalf = 30.0;
// 볼륨 라이트맵이 벽보다 넓은 만큼이다.
constexpr double VolumeMargin = 50.0;
// 상자의 그림자 안이면서 상자에 가리지 않는 벽 자리다(반폭, 위아래).
constexpr double CoreHalfY = 20.0;
constexpr double CoreBottomZ = -188.0;
constexpr double CoreTopZ = -124.0;
// 그림자가 닿지 않는 벽 자리다.
constexpr double OpenLeftY = 150.0;
constexpr double OpenRightY = 300.0;
constexpr double OpenBottomZ = -200.0;
constexpr double OpenTopZ = 200.0;

// 빗금 texture의 바이트다. 진한 채널 A는 두 진하기, R은 그림자 밖에 거의 드러나지 않는 옅은 값이다.
constexpr uint8 HatchingRed = 204;
constexpr uint8 HatchingGreen = 153;
constexpr uint8 HatchingBlue = 102;
constexpr uint8 HatchingDark = 51;
constexpr uint8 HatchingLight = 153;
constexpr float HatchingRepeat = 4.0f;

constexpr float ReflectionRepetition = 1.5f;
constexpr float ReflectionLowStep = 0.25f;
constexpr float ReflectionHighStep = 0.75f;

// M_ToonLit과 M_ToonMetal의 값이다(생성 스크립트와 같다). 거칠기 0.4는 8 bit로 정확하다.
constexpr Vec3d LitBaseColor(0.7, 0.3, 0.15);
constexpr double LitRoughness = 0.4;

// 화소 하나의 상대 오차 한도, 그 한도를 넘어도 되는 화소 비율(계단 경계), 평균 한도다.
constexpr double PixelTolerance = 0.06;
constexpr double OutlierShare = 0.02;
constexpr double MeanTolerance = 0.03;
constexpr double BrightnessFloor = 0.02;
// 시험이 뜻이 있으려면 있어야 하는 최소 밝기와 최소 변화다.
constexpr double MinimumBrightness = 0.01;
constexpr double MinimumChange = 0.05;
// 빗금 두 진하기를 가르는 한도와 각각의 최소 화소 비율이다.
constexpr double ToneTolerance = 0.03;
constexpr double MinimumToneShare = 0.25;
constexpr double MinimumToneCoverage = 0.85;
// N·L ≥ 0이면 ramp의 오른쪽 절반만 읽으므로 평평한 단계는 둘(0.5와 0.75)이다.
constexpr uint32 MinimumDiffuseSteps = 2;
// Deferred는 거친 면의 반사 방향을 법선 쪽으로 기울이고 Forward+는 거울 방향을
// 쓴다(Renderer 30.3절). 반사만 보이는 금속에서는 그만큼 하늘의 다른 곳을 읽는다.
constexpr double ReflectionDirectionMean = 0.08;
constexpr double ReflectionDirectionPixel = 0.25;

struct PixelRect {
    int32 left;
    int32 top;
    int32 right;
    int32 bottom;
};

struct Difference {
    double mean = 0.0;
    double outliers = 0.0;
    double brightness = 0.0;
    uint32 pixels = 0;
};

const char* FrameName(ToonSceneFrame frame) noexcept {
    switch (frame) {
    case ToonSceneFrame::SkyLit:
        return "sky on a dielectric";
    case ToonSceneFrame::SkyMetal:
        return "sky on a metal";
    case ToonSceneFrame::LightsLit:
        return "two lights";
    case ToonSceneFrame::ShadowHatch:
        return "hatched shadow";
    case ToonSceneFrame::ShadowRamp:
        return "shadow in the ramp";
    case ToonSceneFrame::ShadowVolume:
        return "shadow of a volume lightmap";
    default:
        return "";
    }
}

constexpr uint32 IndexOf(ToonSceneFrame frame) noexcept {
    return static_cast<uint32>(frame);
}

usize TexelOf(int32 column, int32 row) noexcept {
    return static_cast<usize>(row) * static_cast<usize>(ToonSceneSize.x) +
           static_cast<usize>(column);
}

// 벽 앞면에서 화소 가운데가 보는 자리다.
Vec3d WallPoint(int32 column, int32 row) noexcept {
    const double half = ToonSceneSize.x * 0.5;
    return Vec3d(1.0, (column + 0.5 - half) / half, (half - row - 0.5) / half) * WallDistance;
}

// 벽의 y·z 범위를 화소로 옮긴 것이다(안쪽으로 자른다).
PixelRect WallRect(double minY, double maxY, double minZ, double maxZ) noexcept {
    const double half = ToonSceneSize.x * 0.5;
    const double scale = half / WallDistance;
    return PixelRect{static_cast<int32>(math::Ceil(half + minY * scale)),
                     static_cast<int32>(math::Ceil(half - maxZ * scale)),
                     static_cast<int32>(math::Floor(half + maxY * scale)),
                     static_cast<int32>(math::Floor(half - minZ * scale))};
}

PixelRect WholeRect() noexcept {
    return PixelRect{0, 0, ToonSceneSize.x, ToonSceneSize.y};
}

Vec3d ColorAt(const Array<uint8>& image, usize texel) noexcept {
    const LinearColor color = MsaaSceneColor(image, texel);
    return Vec3d(color.r, color.g, color.b);
}

double PeakOf(const Vec3d& color) noexcept {
    return math::Max(color.x, math::Max(color.y, color.z));
}

double LargestGap(const Vec3d& a, const Vec3d& b) noexcept {
    return PeakOf(Vec3d(math::Abs(a.x - b.x), math::Abs(a.y - b.y), math::Abs(a.z - b.z)));
}

// rect 안 화소마다 actual과 expected의 상대 오차다. 두 함수는 (열, 행)의 색을 준다.
template <typename Actual, typename Expected>
Difference Compare(const PixelRect& rect, const Actual& actual, const Expected& expected,
                   double pixelTolerance = PixelTolerance) noexcept {
    Difference result;
    for (int32 row = rect.top; row < rect.bottom; ++row) {
        for (int32 column = rect.left; column < rect.right; ++column) {
            const Vec3d got = actual(column, row);
            const Vec3d want = expected(column, row);
            const double peak =
                math::Max(BrightnessFloor, math::Max(PeakOf(want), math::Abs(PeakOf(got))));
            const double relative = LargestGap(got, want) / peak;
            // NaN도 어긋난 화소로 남도록 뒤집어 비교한다.
            const bool close = relative <= pixelTolerance;
            result.outliers += close ? 0.0 : 1.0;
            result.mean += relative <= 1.0 ? relative : 1.0;
            result.brightness += PeakOf(want);
            ++result.pixels;
        }
    }

    if (result.pixels != 0) {
        result.mean /= result.pixels;
        result.outliers /= result.pixels;
        result.brightness /= result.pixels;
    }

    return result;
}

void Expect(const char* what, const char* where, const Difference& difference, ToonSceneCheck check,
            double meanTolerance = MeanTolerance) noexcept {
    const bool ok = difference.pixels != 0 && difference.mean <= meanTolerance &&
                    difference.outliers <= OutlierShare &&
                    difference.brightness >= MinimumBrightness;
    printf("    scene TN %s, %s: mean difference %.4f, outliers %.4f, brightness %.4f, %u pixels\n",
           what, where, difference.mean, difference.outliers, difference.brightness,
           difference.pixels);
    char text[192];
    snprintf(text, sizeof(text), "scene TN %s matches (%s)", what, where);
    check(ok, text);
}

// 벽 화소의 직접광이다. 열린 광원 둘 또는 그림자 광원(그림자 밖)을 쓴다.
Vec3d ReferenceDirect(Span<const render::RenderToonRampSample> ramp, ToonSceneFrame frame,
                      bool unified, int32 column, int32 row) noexcept {
    const render::RenderToonProfileSettings settings = ToonSceneSettings(frame);
    ReferenceToonSurface toon;
    toon.ramp = ramp;
    toon.resolution = render::DefaultToonProfileResolution;
    toon.includeShadow = settings.diffuseRampIncludesShadow;
    toon.unifiedDiffuse = unified;
    // 그림자 밖(투과율 1)에서는 R과 흰색만 읽으므로 A의 두 진하기는 상관없다.
    toon.hatching[0] = HatchingRed / 255.0;
    toon.hatching[1] = HatchingGreen / 255.0;
    toon.hatching[2] = HatchingBlue / 255.0;
    toon.hatching[3] = HatchingDark / 255.0;
    toon.hatchingStrength = settings.hatchingStrength;

    ReferenceSurface surface;
    surface.baseColor = LitBaseColor;
    surface.roughness = LitRoughness;
    surface.shadingModel = ShadingModel::Toon;
    surface.toon = &toon;

    const Vec3d position = WallPoint(column, row);
    const Vec3d normal(-1.0, 0.0, 0.0);
    const Vec3d toCamera = (position * -1.0).NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
    const uint32 first = ToonSceneFrameHasShadow(frame) ? ToonSceneShadowLight : 0u;
    const uint32 count = ToonSceneFrameHasShadow(frame) ? 1u : ToonSceneOpenLightCount;
    Vec3d diffuse;
    Vec3d specular;
    Vec2d weights;
    for (uint32 index = first; index < first + count; ++index) {
        const ReferenceLightSplit split = ReferenceLightContributionSplit(
            surface, position, normal, toCamera, ToonSceneLight(index), ReferenceLightShadow{},
            ReferenceLightingInputs{});
        diffuse = diffuse + split.diffuse;
        specular = specular + split.specular;
        weights = weights + split.toonRamp;
    }

    if (unified) {
        const Vec3d color = ReferenceToonUnifiedRamp(toon, weights);
        diffuse = Vec3d(diffuse.x * color.x, diffuse.y * color.y, diffuse.z * color.z);
    }

    return diffuse + specular;
}

// 그림자 안 화소를 (밝기 ÷ 그림자 없는 확산)으로 재서 두 진하기의 화소 비율을 본다.
void CheckShadowTones(const char* what, Span<const render::RenderToonRampSample> ramp,
                      const Array<uint8>& shadowed, const Array<uint8>& sky, double darkTone,
                      double lightTone, ToonSceneCheck check) noexcept {
    // 그림자 광원의 N·L은 벽 어디서나 같다. 반사는 표면 그림자가 지우므로 확산만 남는다.
    const Vec3d toLight = ShadowLightDirection.NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
    const double position = -toLight.x * 0.5 + 0.5;
    const render::RenderToonRampSample step =
        ReferenceToonRamp(ramp, render::DefaultToonProfileResolution, position);
    const double open = LitBaseColor.x * step.diffuse[0] / math::Pi<double> *
                        ToonSceneLight(ToonSceneShadowLight).color.x;
    const PixelRect rect = WallRect(-CoreHalfY, CoreHalfY, CoreBottomZ, CoreTopZ);
    uint32 dark = 0;
    uint32 light = 0;
    uint32 pixels = 0;
    double sum = 0.0;
    for (int32 row = rect.top; row < rect.bottom; ++row) {
        for (int32 column = rect.left; column < rect.right; ++column) {
            const usize texel = TexelOf(column, row);
            const double ratio = (ColorAt(shadowed, texel).x - ColorAt(sky, texel).x) / open;
            dark += math::Abs(ratio - darkTone) <= ToneTolerance ? 1u : 0u;
            light += math::Abs(ratio - lightTone) <= ToneTolerance ? 1u : 0u;
            sum += ratio;
            ++pixels;
        }
    }

    const double scale = pixels != 0 ? 1.0 / pixels : 0.0;
    const double darkShare = dark * scale;
    const double lightShare = light * scale;
    printf("    scene TN %s: tone %.3f on %.3f, tone %.3f on %.3f of %u pixels, mean %.4f\n", what,
           darkTone, darkShare, lightTone, lightShare, pixels, sum * scale);
    char text[192];
    snprintf(text, sizeof(text), "scene TN %s shows the two hatching tones", what);
    check(darkShare >= MinimumToneShare && lightShare >= MinimumToneShare &&
              darkShare + lightShare >= MinimumToneCoverage,
          text);
}

// point 광원의 확산 ramp가 벽에서 몇 단계나 보이는가다.
uint32 CountDiffuseSteps(Span<const render::RenderToonRampSample> ramp) noexcept {
    const render::RenderLightDesc light = ToonSceneLight(1);
    double steps[8] = {};
    uint32 count = 0;
    for (int32 row = 0; row < ToonSceneSize.y; ++row) {
        for (int32 column = 0; column < ToonSceneSize.x; ++column) {
            const Vec3d toLight =
                (light.position - WallPoint(column, row)).NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
            const double value = ReferenceToonRamp(ramp, render::DefaultToonProfileResolution,
                                                   -toLight.x * 0.5 + 0.5)
                                     .diffuse[0];
            // 계단의 평평한 자리만 센다(기본 ramp는 0.25씩 오른다).
            const double level = value * 4.0;
            if (math::Abs(level - math::Floor(level + 0.5)) > 1e-4) {
                continue;
            }

            bool known = false;
            for (uint32 index = 0; index < count; ++index) {
                known = known || math::Abs(steps[index] - value) < 1e-3;
            }

            if (!known && count < 8) {
                steps[count++] = value;
            }
        }
    }

    return count;
}

} // namespace

render::ViewDesc MakeToonSceneView(render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = ToonSceneSize;
    view.bufferSize = ToonSceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    // 볼륨 라이트맵을 켠 프레임도 하늘 프레임을 빼면 직접광만 남아야 한다.
    view.reflectionMixingSettings.enabled = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RenderLightDesc ToonSceneLight(uint32 index) noexcept {
    render::RenderLightDesc desc;
    desc.castShadows = false;
    if (index == 1) {
        // 벽 가까이에 있어 N·L이 넓게 바뀐다. directional과 밝기가 비슷한 자리가 넓어야 ramp를
        // 광원마다 읽은 것과 합쳐 읽은 것이 갈린다.
        desc.position = Vec3d(WallDistance - 60.0, 60.0, -40.0);
        desc.attenuationRadius = 2000.0;
        desc.color = Vec3d(40000.0, 52000.0, 60000.0);
        return desc;
    }

    const bool shadow = index == ToonSceneShadowLight;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = (shadow ? ShadowLightDirection : Vec3d(-0.5, -0.4, 0.6))
                         .NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
    desc.tangent =
        (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
            .NormalizedOr(Vec3d(0.0, 1.0, 0.0));
    desc.color = shadow ? Vec3d(4.0, 4.0, 4.0) : Vec3d(2.0, 1.9, 1.7);
    desc.castShadows = shadow;
    return desc;
}

render::RenderLightDesc ToonSceneBakedLight() noexcept {
    render::RenderLightDesc desc = ToonSceneLight(ToonSceneShadowLight);
    desc.mobility = render::RenderLightMobility::Stationary;
    desc.castStaticShadows = true;
    desc.precomputedValid = true;
    desc.shadowMapChannel = 0;
    desc.dynamicShadowDistance = 0.0;
    return desc;
}

render::RenderVolumeLightmapDesc ToonSceneVolume::Desc() noexcept {
    const Vec3d extent(VolumeMargin, WallHalf.y + VolumeMargin, WallHalf.z + VolumeMargin);
    const Vec3d center(WallDistance, 0.0, 0.0);
    render::RenderVolumeLightmapDesc desc;
    desc.bounds = Box<double>{center - extent, center + extent};
    desc.indirectionDimensions = IntVec3(1, 1, 1);
    desc.indirection = Span<const uint8>(indirection_, sizeof(indirection_));
    desc.brickSize = BrickSize;
    desc.brickDataDimensions = IntVec3(PaddedSize, PaddedSize, PaddedSize);
    desc.ambientVector = {graphics::PixelFormat::RG11B10Ufloat,
                          Span<const uint8>(zeros_, sizeof(zeros_))};
    for (render::RenderVolumeLightmapLayer& layer : desc.shCoefficients) {
        layer = {graphics::PixelFormat::RGBA8Unorm, Span<const uint8>(zeros_, sizeof(zeros_))};
    }

    desc.directionalLightShadowing = {graphics::PixelFormat::R8Unorm,
                                      Span<const uint8>(zeros_, TexelCount)};
    desc.status = &status_;
    return desc;
}

Mat4d ToonSceneWallTransform() noexcept {
    return Mat4d::Scale(WallHalf * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(Vec3d(WallDistance + WallHalf.x, 0.0, 0.0));
}

Mat4d ToonSceneOccluderTransform() noexcept {
    const Vec3d toLight = ShadowLightDirection.NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
    return Mat4d::Scale(Vec3d(OccluderHalf, OccluderHalf, OccluderHalf) * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(Vec3d(WallDistance, 0.0, ShadowCenterZ) + toLight * OccluderOffset);
}

bool ToonSceneFrameHasShadow(ToonSceneFrame frame) noexcept {
    return frame == ToonSceneFrame::ShadowHatch || frame == ToonSceneFrame::ShadowRamp ||
           frame == ToonSceneFrame::ShadowVolume;
}

render::RenderToonProfileSettings ToonSceneSettings(ToonSceneFrame frame) noexcept {
    render::RenderToonProfileSettings settings;
    settings.specularIndirectRepetition = ReflectionRepetition;
    settings.hatchingSize = HatchingRepeat;
    settings.hatchingStrength = ToonSceneFrameHasShadow(frame) ? 1.0f : 0.0f;
    settings.diffuseRampIncludesShadow = frame == ToonSceneFrame::ShadowRamp;
    return settings;
}

bool BuildToonSceneRamp(Span<const render::RenderToonRampSample> asset,
                        Array<render::RenderToonRampSample>& out) noexcept {
    if (!out.TryResize(asset.Size())) {
        return false;
    }

    for (usize index = 0; index < asset.Size(); ++index) {
        out[index] = asset[index];
        out[index].specularIndirect =
            index * 2 < asset.Size() ? ReflectionLowStep : ReflectionHighStep;
    }

    return true;
}

bool BuildToonSceneHatching(Array<uint8>& out) noexcept {
    constexpr usize Channels = 4;
    if (!out.TryResize(usize{ToonSceneHatchingSize} * ToonSceneHatchingSize * Channels)) {
        return false;
    }

    for (usize texel = 0; texel * Channels < out.Size(); ++texel) {
        out[texel * Channels] = HatchingRed;
        out[texel * Channels + 1] = HatchingGreen;
        out[texel * Channels + 2] = HatchingBlue;
        out[texel * Channels + 3] = texel % ToonSceneHatchingSize < ToonSceneHatchingSize / 2
                                        ? HatchingDark
                                        : HatchingLight;
    }

    return true;
}

bool ToonSceneRunDrawn(ToonSceneRun run, const ToonSceneStorages& storages) noexcept {
    switch (run) {
    case ToonSceneRun::GBuffer:
    case ToonSceneRun::Options:
        return storages.gbuffer;
    case ToonSceneRun::Layered:
        return storages.layered;
    case ToonSceneRun::ForwardPlus:
        return true;
    case ToonSceneRun::Count:
        break;
    }

    return false;
}

void CheckToonScene(Span<const render::RenderToonRampSample> ramp,
                    const ToonSceneImages* const (&images)[ToonSceneRunCount],
                    const ToonSceneStorages& storages, ToonSceneCheck check) noexcept {
    const usize bytes =
        static_cast<usize>(ToonSceneSize.x) * static_cast<usize>(ToonSceneSize.y) * 8;
    bool ready = ramp.Size() == render::RenderToonRampSamples;
    for (uint32 run = 0; run < ToonSceneRunCount; ++run) {
        if (!ToonSceneRunDrawn(static_cast<ToonSceneRun>(run), storages)) {
            continue;
        }

        for (const Array<uint8>& frame : images[run]->frames) {
            ready = ready && frame.Size() == bytes;
        }
    }

    check(ready, "scene TN frames of every run read back");
    if (!ready) {
        return;
    }

    const auto runImages = [&images](ToonSceneRun run) noexcept -> const ToonSceneImages& {
        return *images[static_cast<uint32>(run)];
    };
    const auto colorOf = [](const Array<uint8>& image) noexcept {
        return [&image](int32 column, int32 row) noexcept {
            return ColorAt(image, TexelOf(column, row));
        };
    };
    // 하늘빛 프레임을 빼 직접광만 남긴다.
    const auto directOf = [](const ToonSceneImages& run, ToonSceneFrame frame) noexcept {
        return [&run, frame](int32 column, int32 row) noexcept {
            const usize texel = TexelOf(column, row);
            return ColorAt(run.frames[IndexOf(frame)], texel) -
                   ColorAt(run.frames[IndexOf(ToonSceneFrame::SkyLit)], texel);
        };
    };
    const auto referenceOf = [ramp](ToonSceneFrame frame, bool unified) noexcept {
        return [ramp, frame, unified](int32 column, int32 row) noexcept {
            return ReferenceDirect(ramp, frame, unified, column, row);
        };
    };

    // CPU 식과 견주고 다른 실행의 기준이 되는 실행이다.
    const ToonSceneImages& base =
        runImages(storages.gbuffer ? ToonSceneRun::GBuffer : ToonSceneRun::ForwardPlus);
    const uint32 steps = CountDiffuseSteps(ramp);
    printf("    scene TN point light shows %u diffuse steps\n", steps);
    check(steps >= MinimumDiffuseSteps, "scene TN point light crosses several ramp steps");
    Expect("direct light of a toon surface", "each light reads the ramp",
           Compare(WholeRect(), directOf(base, ToonSceneFrame::LightsLit),
                   referenceOf(ToonSceneFrame::LightsLit, false)),
           check);
    // 두 설정은 Deferred 조명 pass에만 있다.
    if (storages.gbuffer) {
        const ToonSceneImages& options = runImages(ToonSceneRun::Options);
        Expect("direct light of a toon surface", "the lights share one ramp read",
               Compare(WholeRect(), directOf(options, ToonSceneFrame::LightsLit),
                       referenceOf(ToonSceneFrame::LightsLit, true)),
               check);
        const Difference merged = Compare(WholeRect(), referenceOf(ToonSceneFrame::LightsLit, true),
                                          referenceOf(ToonSceneFrame::LightsLit, false));
        check(merged.mean >= MinimumChange, "scene TN sharing the ramp changes the picture");

        const Array<uint8>& smooth = base.frames[IndexOf(ToonSceneFrame::SkyMetal)];
        const Array<uint8>& stepped = options.frames[IndexOf(ToonSceneFrame::SkyMetal)];
        const auto quantized = [ramp, &smooth](int32 column, int32 row) noexcept {
            return ReferenceToonQuantize(ramp, render::DefaultToonProfileResolution,
                                         ReflectionRepetition,
                                         ColorAt(smooth, TexelOf(column, row)));
        };
        Expect("reflection split into steps", FrameName(ToonSceneFrame::SkyMetal),
               Compare(WholeRect(), colorOf(stepped), quantized), check);
        check(Compare(WholeRect(), colorOf(stepped), colorOf(smooth)).mean >= MinimumChange,
              "scene TN splitting the reflection changes the picture");
    }

    const PixelRect open = WallRect(OpenLeftY, OpenRightY, OpenBottomZ, OpenTopZ);
    const ToonSceneFrame shadowFrames[] = {ToonSceneFrame::ShadowHatch, ToonSceneFrame::ShadowRamp};
    for (const ToonSceneFrame frame : shadowFrames) {
        Expect("lit wall beside a shadow", FrameName(frame),
               Compare(open, directOf(base, frame), referenceOf(frame, false)), check);
    }

    const Array<uint8>& sky = base.frames[IndexOf(ToonSceneFrame::SkyLit)];
    const double darkTone = HatchingDark / 255.0;
    const double lightTone = HatchingLight / 255.0;
    CheckShadowTones("hatched shadow", ramp, base.frames[IndexOf(ToonSceneFrame::ShadowHatch)], sky,
                     darkTone, lightTone, check);
    // ramp 자리 0.155와 0.466의 단계(0, 0.25)를 그림자 없는 단계(0.75)로 나눈 값이다.
    CheckShadowTones("shadow in the ramp", ramp, base.frames[IndexOf(ToonSceneFrame::ShadowRamp)],
                     sky, 0.0, 1.0 / 3.0, check);
    if (base.readsMasks) {
        CheckShadowTones("shadow of a volume lightmap", ramp,
                         base.frames[IndexOf(ToonSceneFrame::ShadowVolume)], sky, darkTone,
                         lightTone, check);
    } else {
        printf("    scene TN: this view reads no baked shadows, the volume lightmap frame is not "
               "compared\n");
    }

    if (!storages.gbuffer) {
        return;
    }

    const struct {
        ToonSceneRun run;
        const char* name;
    } others[] = {{ToonSceneRun::Layered, "layered storage of a toon surface"},
                  {ToonSceneRun::ForwardPlus, "Forward+ toon surface"}};
    for (const auto& other : others) {
        if (!ToonSceneRunDrawn(other.run, storages)) {
            continue;
        }

        for (uint32 frame = 0; frame < ToonSceneFrameCount; ++frame) {
            if (frame == IndexOf(ToonSceneFrame::ShadowVolume) &&
                runImages(other.run).readsMasks != base.readsMasks) {
                continue;
            }

            const bool mirror = other.run == ToonSceneRun::ForwardPlus &&
                                frame == IndexOf(ToonSceneFrame::SkyMetal);
            Expect(other.name, FrameName(static_cast<ToonSceneFrame>(frame)),
                   Compare(WholeRect(), colorOf(runImages(other.run).frames[frame]),
                           colorOf(base.frames[frame]),
                           mirror ? ReflectionDirectionPixel : PixelTolerance),
                   check, mirror ? ReflectionDirectionMean : MeanTolerance);
        }
    }
}

} // namespace sandbox
