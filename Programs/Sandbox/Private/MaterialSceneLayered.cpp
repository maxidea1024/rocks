#include "MaterialSceneLayered.h"

#include "MaterialSceneMsaa.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GBufferEncoding.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

// 앞면이 카메라를 보는 상자들의 앞면 거리와 반변(cm)이다.
constexpr double BoxDistance = 300.0;
constexpr double BoxHalf = 28.0;
constexpr double BoxSpacingY = 120.0;
constexpr double BoxSpacingZ = 90.0;
constexpr double BoxTopZ = 200.0;
constexpr uint32 BoxColumns = 3;
constexpr double WallDistance = 320.0;
constexpr double WallCenterZ = -140.0;
constexpr Vec3d WallHalf(10.0, 280.0, 100.0);
constexpr double DecalSpacingY = 180.0;
constexpr double DecalHalf = 50.0;
constexpr double DecalHalfDepth = 30.0;
constexpr double CubeMeshHalf = 50.0;
// 판의 앞면은 벽 앞 이 거리이고 두께는 그 절반이다.
constexpr double PanelGap = 2.0;

// M_LayerGlass가 수직으로 통과시키는 비율과 M_LayerGlassGrey·M_LayerHalfLit의 coverage다.
constexpr double GlassTransmittance[3] = {0.3, 0.6, 0.9};
constexpr double PanelCoverage = 0.5;
// M_UnlitTransmittance의 투과 색이다. 발광은 벽 M_UnlitConstant와 같다.
constexpr double UnlitTransmittance[3] = {0.8, 0.4, 0.2};

// M_LayerMix의 가로 비율(B)과 M_LayerCoat의 겉층 coverage(B)다.
constexpr double MixForeground = 0.25;
constexpr double CoatCoverage = 0.4;
// M_LayerTiltMix의 가로 비율(M_LayerTiltB)이다.
constexpr double TiltForeground = 0.5;

// 자리를 이 비율만큼 안으로 줄여 읽는다(가장자리 화소는 두 면이 섞이지 않지만 상자 옆면이 든다).
constexpr double RegionInset = 0.85;
// 평균 상대 오차와 화소 하나의 상대 오차 한도다. GBuffer는 색을 8 bit sRGB로 저장하고 다층 저장은
// 그 앞에 한 번 더 양자화한다.
constexpr double MeanTolerance = 0.03;
constexpr double PixelTolerance = 0.12;
// Forward+의 환경 반사는 테이블이 아니라 근사식을 쓴다(Renderer 30.2절). 거칠기 0.35의 금속에서 17%
// 어둡다.
constexpr double ForwardMetalMeanTolerance = 0.16;
constexpr double ForwardMetalPixelTolerance = 0.2;
// Eye의 F0는 다층 저장에서 0.028로 고정이고 GBuffer 저장은 머티리얼의 specular다(LSD16).
constexpr double EyeMeanTolerance = 0.08;
constexpr double EyePixelTolerance = 0.3;
// 법선 decal의 오른쪽 가장자리에서 밝기의 계단을 재는 자리다: 가장자리에서 안팎으로 이 픽셀만큼
// 떨어진 두 열씩, 벽 가운데의 위아래 이만큼이다.
constexpr int32 StepGap = 2;
constexpr int32 StepColumns = 2;
constexpr int32 StepHalfRows = 12;
// 산란을 끈 계단의 최소 대비와, 무뎌진 계단이 남기는 대비의 상한이다. 가장 짧은 MFP(파랑)는
// 픽셀보다 훨씬 작아 그대로다.
constexpr double MinimumStep = 0.05;
// 겉층 아래의 단차는 겉층의 반사에 묻혀 더 작다.
constexpr double MinimumCoatedStep = 0.02;
constexpr double BlurredStep = 0.85;
constexpr double SharpStepTolerance = 0.05;
// 고른 빛에서 산란과 흐림이 색을 바꾸지 않는 정도다. 멀리 간 빛 조금은 decal 자리에서 온다.
constexpr double UniformTolerance = 0.05;
// 거친 확산이 A를 바꾸는 정도의 하한과, 저장마다의 바뀐 비율이 다른 정도의 상한이다.
constexpr double RoughDiffuseContrast = 0.015;
constexpr double RoughDiffuseMeanTolerance = 0.015;
constexpr double RoughDiffusePixelTolerance = 0.04;
// M_LayerGlint의 조각이 덮는 비율과, 벽 평균의 상대 오차·화소 밝기의 상대 편차 한도다. 화소 하나에
// 조각이 열 개쯤 있다.
constexpr double GlintDensity = 0.5;
constexpr double GlintMeanTolerance = 0.06;
constexpr double MinimumGlintDeviation = 0.08;
constexpr double MaximumSmoothDeviation = 0.02;
// SpecularProfile 벽의 두 곡선 색과, B에 그 곱을 곱한 값과의 차다. GBuffer 저장은 F90을 담지 못해
// 조금 더 다르다.
constexpr float SpecularProfileView[3] = {0.5f, 1.0f, 1.0f};
constexpr float SpecularProfileLight[3] = {1.0f, 0.8f, 1.0f};
constexpr double SpecularProfileMeanTolerance = 0.015;
constexpr double SpecularProfileBakedMeanTolerance = 0.03;
constexpr double SpecularProfilePixelTolerance = 0.05;
// 어두운 자리의 상대 오차가 커지지 않게 하는 바닥 값이다.
constexpr double BrightnessFloor = 0.02;
// 자리마다 최소 밝기와, A와 B 벽이 서로 다른 정도의 하한이다.
constexpr double MinimumBrightness = 0.01;
constexpr double MinimumContrast = 0.2;
// Rect 실행의 rect light는 같은 자리의 point보다 이만큼 밝다. 그래서 rect light가 비춘 상자는
// Dynamic 실행보다 밝고, 비추지 못하면 point의 몫이 빠져 어둡다. 밝기가 같으면 비춘 상자와 그러지
// 못한 상자를 가를 수 없다.
constexpr double RectBrightness = 4.0;
// 상자가 밝아진 몫이 Rect 실행의 밝기에서 차지하는 비율의 하한이다. 두 저장을 견주는 평균 한도보다
// 크다.
constexpr double MinimumRectGain = 0.05;
// Rect 실행의 rect light가 향하는 곳과 반너비·반높이(cm)다.
constexpr Vec3d RectTarget(BoxDistance, 0.0, 60.0);
constexpr double RectHalfWidth = 40.0;
constexpr double RectHalfHeight = 30.0;
// GBuffer C 알파의 간접 조도는 8 bit log2라 한 칸이 4.4 %이고 dither가 반 칸을 더한다.
constexpr double IrradianceMeanTolerance = 0.03;
constexpr double IrradiancePixelTolerance = 0.1;

// Baked의 광원 색이다. 채널을 갈라 두어 광원마다의 몫을 따로 볼 수 있다. 채널 번호는 장면 LM의 정적
// 그림자 texel을 따른다: 2는 중간 값이고 1은 완전히 가려졌다.
constexpr Vec3d BakedSunColor(4.0, 0.0, 0.0);
constexpr Vec3d BakedPointColor(0.0, 0.0, 140000.0);
constexpr int32 BakedSunChannel = 2;
constexpr int32 BakedPointChannel = 1;
// 가려진 point가 더하는 색의 한도와, 가려지지 않은 광원이 적어도 더해야 하는 색의 비율이다.
constexpr double OccludedTolerance = 0.01;
constexpr double MinimumLightShare = 0.1;

struct Region {
    const char* name;
    double distance;
    double y;
    double z;
    double halfY;
    double halfZ;
};

struct Difference {
    double mean = 0.0;
    double worst = 0.0;
    double brightness = 0.0;
    // 채널마다 두 화면의 평균과, 화소마다의 차이가 그 평균에서 흩어진 표준편차다.
    double actualMean[3] = {};
    double expectedMean[3] = {};
    double deviation[3] = {};
    uint32 pixels = 0;
};

const char* BoxName(LayeredSceneBox box) noexcept {
    switch (box) {
    case LayeredSceneBox::DefaultLit:
        return "DefaultLit";
    case LayeredSceneBox::Unlit:
        return "Unlit";
    case LayeredSceneBox::Subsurface:
        return "Subsurface";
    case LayeredSceneBox::ClearCoat:
        return "ClearCoat";
    case LayeredSceneBox::Cloth:
        return "Cloth";
    case LayeredSceneBox::TwoSidedFoliage:
        return "TwoSidedFoliage";
    case LayeredSceneBox::Eye:
        return "Eye";
    case LayeredSceneBox::Hair:
        return "Hair";
    case LayeredSceneBox::SubsurfaceProfile:
        return "SubsurfaceProfile";
    case LayeredSceneBox::ClothUnbaked:
        return "Cloth without a lightmap";
    default:
        return "";
    }
}

Vec3d BoxFront(LayeredSceneBox box) noexcept {
    // 격자 밖, 맨 윗줄의 오른쪽이다.
    if (box == LayeredSceneBox::ClothUnbaked) {
        return Vec3d(BoxDistance, 2.0 * BoxSpacingY, BoxTopZ);
    }

    const uint32 index = static_cast<uint32>(box);
    const double column = static_cast<double>(index % BoxColumns) - 1.0;
    const double row = static_cast<double>(index / BoxColumns);
    return Vec3d(BoxDistance, column * BoxSpacingY, BoxTopZ - row * BoxSpacingZ);
}

double DecalY(LayeredSceneDecal decal) noexcept {
    return (static_cast<double>(static_cast<uint32>(decal)) - 1.0) * DecalSpacingY;
}

Region BoxRegion(LayeredSceneBox box) noexcept {
    const Vec3d front = BoxFront(box);
    return Region{BoxName(box), front.x, front.y, front.z, BoxHalf, BoxHalf};
}

// 벽의 자리다: decal 셋과 decal이 없는 사이 하나다.
constexpr uint32 WallRegionCount = LayeredSceneDecalCount + 1;

Region WallRegion(uint32 index) noexcept {
    const char* const names[LayeredSceneDecalCount] = {"base color decal", "normal decal",
                                                       "emissive decal"};
    if (index < LayeredSceneDecalCount) {
        return Region{names[index], WallDistance, DecalY(static_cast<LayeredSceneDecal>(index)),
                      WallCenterZ,  DecalHalf,    DecalHalf};
    }

    // decal 사이의 빈 띠다.
    const double gap = (DecalSpacingY - DecalHalf * 2.0) * 0.5;
    return Region{"bare wall", WallDistance, DecalSpacingY * 0.5, WallCenterZ, gap, WallHalf.z};
}

// region 안 화소마다 expected(texel)와 actual(texel)의 상대 오차다. 채널마다 재고 큰 쪽의 밝기로
// 나눈다.
template <typename Actual, typename Expected>
Difference CompareRegion(const Region& region, const Actual& actual,
                         const Expected& expected) noexcept {
    const double half = LayeredSceneSize.x * 0.5;
    const double scale = half / region.distance;
    const int32 left =
        static_cast<int32>(math::Ceil(half + (region.y - region.halfY * RegionInset) * scale));
    const int32 right =
        static_cast<int32>(math::Floor(half + (region.y + region.halfY * RegionInset) * scale));
    const int32 top =
        static_cast<int32>(math::Ceil(half - (region.z + region.halfZ * RegionInset) * scale));
    const int32 bottom =
        static_cast<int32>(math::Floor(half - (region.z - region.halfZ * RegionInset) * scale));
    Difference result;
    for (int32 row = top; row < bottom; ++row) {
        for (int32 column = left; column < right; ++column) {
            const usize texel = static_cast<usize>(row) * static_cast<usize>(LayeredSceneSize.x) +
                                static_cast<usize>(column);
            const LinearColor got = actual(texel);
            const LinearColor want = expected(texel);
            const double gotChannels[] = {got.r, got.g, got.b};
            const double wantChannels[] = {want.r, want.g, want.b};
            double peak = BrightnessFloor;
            double error = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                peak = math::Max(peak, math::Max(gotChannels[channel], wantChannels[channel]));
                error = math::Max(error, math::Abs(gotChannels[channel] - wantChannels[channel]));
            }

            const double relative = error / peak;
            result.mean += relative;
            // NaN도 실패로 남도록 뒤집어 비교한다.
            result.worst = relative <= result.worst ? result.worst : relative;
            result.brightness += math::Max(want.r, math::Max(want.g, want.b));
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double difference = gotChannels[channel] - wantChannels[channel];
                result.actualMean[channel] += gotChannels[channel];
                result.expectedMean[channel] += wantChannels[channel];
                result.deviation[channel] += difference * difference;
            }

            ++result.pixels;
        }
    }

    if (result.pixels != 0) {
        result.mean /= result.pixels;
        result.brightness /= result.pixels;
        for (uint32 channel = 0; channel < 3; ++channel) {
            result.actualMean[channel] /= result.pixels;
            result.expectedMean[channel] /= result.pixels;
            const double shift = result.actualMean[channel] - result.expectedMean[channel];
            const double variance = result.deviation[channel] / result.pixels - shift * shift;
            result.deviation[channel] = math::Sqrt(math::Max(variance, 0.0));
        }
    }

    return result;
}

auto ColorsOf(const Array<uint8>& image) noexcept {
    return [&image](usize texel) noexcept { return MsaaSceneColor(image, texel); };
}

template <typename Expected>
Difference CompareRegion(const Region& region, const Array<uint8>& actual,
                         const Expected& expected) noexcept {
    return CompareRegion(region, ColorsOf(actual), expected);
}

void Expect(const char* what, const Region& region, const Difference& difference,
            double meanTolerance, double pixelTolerance, LayeredSceneCheck check) noexcept {
    const bool ok = difference.pixels != 0 && difference.mean <= meanTolerance &&
                    difference.worst <= pixelTolerance &&
                    difference.brightness >= MinimumBrightness;
    printf("    scene LS %s, %s: mean difference %.4f, worst %.4f, brightness %.4f, %u pixels\n",
           what, region.name, difference.mean, difference.worst, difference.brightness,
           difference.pixels);
    char text[192];
    snprintf(text, sizeof(text), "scene LS %s matches at the %s", what, region.name);
    check(ok, text);
}

using ChannelValues = double[3];

// 배경에 multiply를 곱하고 add를 더한 색이다. dual-source가 없으면 곱하는 값이 회색(평균)이다.
LinearColor Composite(const LinearColor& background, const ChannelValues& multiply,
                      const LinearColor& add, bool colored) noexcept {
    const double grey = (multiply[0] + multiply[1] + multiply[2]) / 3.0;
    const auto channel = [colored, grey](float behind, double through, float light) noexcept {
        return static_cast<float>(behind * (colored ? through : grey) + light);
    };
    return LinearColor(channel(background.r, multiply[0], add.r),
                       channel(background.g, multiply[1], add.g),
                       channel(background.b, multiply[2], add.b), 1.0f);
}

// 판 앞면 법선과 이 화소의 시선이 이루는 각의 코사인이다(시야각 90도, 판은 시선 축에 수직).
double PanelNoV(usize texel) noexcept {
    const double half = LayeredSceneSize.x * 0.5;
    const usize width = static_cast<usize>(LayeredSceneSize.x);
    const double x = (static_cast<double>(texel % width) + 0.5 - half) / half;
    const double y = (static_cast<double>(texel / width) + 0.5 - half) / half;
    return 1.0 / math::Sqrt(1.0 + x * x + y * y);
}

LinearColor MixColors(const LinearColor& a, const LinearColor& b, double weightB) noexcept {
    const float share = static_cast<float>(weightB);
    return LinearColor(a.r + (b.r - a.r) * share, a.g + (b.g - a.g) * share,
                       a.b + (b.b - a.b) * share, 1.0f);
}

// 벽 둘의 무게 합이다.
auto WeightedWalls(const LayeredSceneImages& images, LayeredSceneWall a, LayeredSceneWall b,
                   double weightB) noexcept {
    return [&imageA = images.At(a), &imageB = images.At(b), weightB](usize texel) noexcept {
        return MixColors(MsaaSceneColor(imageA, texel), MsaaSceneColor(imageB, texel), weightB);
    };
}

// 어느 채널이 어느 쪽으로 다른지, 화소마다 흩어진 차이인지 고르게 치우친 차이인지를 낸다.
void PrintChannels(const Difference& difference) noexcept {
    const double* actual = difference.actualMean;
    const double* expected = difference.expectedMean;
    const double* deviation = difference.deviation;
    printf("        channel means (%.5f, %.5f, %.5f), expected (%.5f, %.5f, %.5f), deviation of "
           "the difference (%.5f, %.5f, %.5f)\n",
           actual[0], actual[1], actual[2], expected[0], expected[1], expected[2], deviation[0],
           deviation[1], deviation[2]);
}

// 겉층 c가 불투명하면 아래층의 직접광은 (1 − c)², 하늘빛과 발광, 구운 확산은 1 − c가 남는다.
auto CoatedSlab(const LayeredSceneImages& images) noexcept {
    return [&images](usize texel) noexcept {
        const LinearColor a = MsaaSceneColor(images.At(LayeredSceneWall::SlabA), texel);
        const LinearColor b = MsaaSceneColor(images.At(LayeredSceneWall::SlabB), texel);
        const LinearColor sky = MsaaSceneColor(images.At(LayeredSceneWall::SlabASky), texel);
        const float coat = static_cast<float>(CoatCoverage);
        const auto channel = [coat](float base, float top, float indirect) noexcept {
            const float open = 1.0f - coat;
            return top * coat + (indirect + (base - indirect) * open) * open;
        };
        return LinearColor(channel(a.r, b.r, sky.r), channel(a.g, b.g, sky.g),
                           channel(a.b, b.b, sky.b), 1.0f);
    };
}

// 층을 가진 벽들을 같은 실행의 slab 벽들과 대조한다.
void CheckLayeredWalls(const LayeredSceneImages& images, uint32 region,
                       LayeredSceneCheck check) noexcept {
    const Region wall = WallRegion(region);
    if (region == LayeredSceneDecalCount) {
        // 두 slab이 비슷해 보이면 아래 무게 합 비교가 아무것도 말하지 않는다(decal이 없는 자리).
        const auto differ = [&images, &wall](LayeredSceneWall a, LayeredSceneWall b) noexcept {
            return CompareRegion(wall, images.At(a), ColorsOf(images.At(b))).mean >=
                   MinimumContrast;
        };
        check(differ(LayeredSceneWall::SlabA, LayeredSceneWall::SlabB) &&
                  differ(LayeredSceneWall::TiltA, LayeredSceneWall::TiltB) &&
                  differ(LayeredSceneWall::Profile, LayeredSceneWall::ProfileB),
              "scene LS slabs look different from each other");
        // 산란이 decal 경계를 번지게 하므로 decal이 없는 자리만 본다.
        Expect("horizontal mix of two scattering slabs", wall,
               CompareRegion(wall, images.At(LayeredSceneWall::ProfileMix),
                             WeightedWalls(images, LayeredSceneWall::Profile,
                                           LayeredSceneWall::ProfileB, MixForeground)),
               MeanTolerance, PixelTolerance, check);
    }

    Expect("horizontal mix of two slabs", wall,
           CompareRegion(wall, images.At(LayeredSceneWall::Mix),
                         WeightedWalls(images, LayeredSceneWall::SlabA, LayeredSceneWall::SlabB,
                                       MixForeground)),
           MeanTolerance, PixelTolerance, check);
    Expect("horizontal mix of two tilted slabs", wall,
           CompareRegion(wall, images.At(LayeredSceneWall::TiltMix),
                         WeightedWalls(images, LayeredSceneWall::TiltA, LayeredSceneWall::TiltB,
                                       TiltForeground)),
           MeanTolerance, PixelTolerance, check);
    Expect("coat that covers part of the base", wall,
           CompareRegion(wall, images.At(LayeredSceneWall::Coat), CoatedSlab(images)),
           MeanTolerance, PixelTolerance, check);
}

struct StepContrast {
    double channels[3] = {};
};

// 법선 decal 가장자리 안팎의 밝기 차 ÷ 합이다.
StepContrast DecalStep(const Array<uint8>& image) noexcept {
    const double half = LayeredSceneSize.x * 0.5;
    const double scale = half / WallDistance;
    const double edgeY = DecalY(LayeredSceneDecal::NormalRoughness) + DecalHalf;
    const int32 edge = static_cast<int32>(math::Floor(half + edgeY * scale + 0.5));
    const int32 center = static_cast<int32>(half - WallCenterZ * scale);
    double inside[3] = {};
    double outside[3] = {};
    for (int32 row = center - StepHalfRows; row < center + StepHalfRows; ++row) {
        for (int32 column = 0; column < StepColumns; ++column) {
            const auto add = [&image, row](int32 x, double (&sum)[3]) noexcept {
                const LinearColor color = MsaaSceneColor(
                    image, static_cast<usize>(row) * static_cast<usize>(LayeredSceneSize.x) +
                               static_cast<usize>(x));
                sum[0] += color.r;
                sum[1] += color.g;
                sum[2] += color.b;
            };
            add(edge - StepGap - column, inside);
            add(edge + StepGap - 1 + column, outside);
        }
    }

    StepContrast result;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double sum = math::Max(inside[channel] + outside[channel], BrightnessFloor);
        result.channels[channel] = math::Abs(inside[channel] - outside[channel]) / sum;
    }

    return result;
}

// 기준 벽에 곱한 비율의 평균과 상대 편차다(초록 채널, decal이 없는 자리).
struct ShareStatistics {
    double mean = 0.0;
    double deviation = 0.0;
};

ShareStatistics WallShare(const Array<uint8>& image, const Array<uint8>& reference) noexcept {
    const Region bare = WallRegion(LayeredSceneDecalCount);
    double sum = 0.0;
    double squares = 0.0;
    double count = 0.0;
    // 견주는 색 대신 화소마다 비율을 모은다.
    CompareRegion(bare, image, [&](usize texel) noexcept {
        const double base =
            math::Max(static_cast<double>(MsaaSceneColor(reference, texel).g), 1.0e-6);
        const double share = MsaaSceneColor(image, texel).g / base;
        sum += share;
        squares += share * share;
        count += 1.0;
        return MsaaSceneColor(image, texel);
    });
    ShareStatistics result;
    if (count > 0.0) {
        result.mean = sum / count;
        const double variance = math::Max(squares / count - result.mean * result.mean, 0.0);
        result.deviation = math::Sqrt(variance) / math::Max(result.mean, 1.0e-6);
    }

    return result;
}

// 글린트 벽은 B에 조각의 비율을 곱한 것이다. closure를 담으면 화소마다 다르고 아니면 고르다.
void CheckGlintWall(const LayeredSceneImages& images, bool closures, const char* run,
                    LayeredSceneCheck check) noexcept {
    const ShareStatistics share =
        WallShare(images.At(LayeredSceneWall::Glint), images.At(LayeredSceneWall::SlabB));
    printf("    scene LS %s glint wall: mean share %.4f, deviation %.4f\n", run, share.mean,
           share.deviation);
    char text[128];
    snprintf(text, sizeof(text), "scene LS %s glint keeps the covered share of the lobe", run);
    check(math::Abs(share.mean / GlintDensity - 1.0) <= GlintMeanTolerance, text);
    snprintf(text, sizeof(text), "scene LS %s glint %s", run,
             closures ? "sparkles pixel by pixel" : "is baked evenly");
    check(closures ? share.deviation >= MinimumGlintDeviation
                   : share.deviation <= MaximumSmoothDeviation,
          text);
}

// SpecularProfile 벽은 B에 두 곡선의 곱을 곱한 것이다.
void CheckSpecularProfileWall(const LayeredSceneImages& images, bool closures, const char* run,
                              LayeredSceneCheck check) noexcept {
    const Array<uint8>& slab = images.At(LayeredSceneWall::SlabB);
    const Region bare = WallRegion(LayeredSceneDecalCount);
    char text[128];
    snprintf(text, sizeof(text), "%s specular profile", run);
    Expect(text, bare,
           CompareRegion(bare, images.At(LayeredSceneWall::SpecularProfile),
                         [&slab](usize texel) noexcept {
                             const LinearColor base = MsaaSceneColor(slab, texel);
                             return LinearColor(
                                 base.r * SpecularProfileView[0] * SpecularProfileLight[0],
                                 base.g * SpecularProfileView[1] * SpecularProfileLight[1],
                                 base.b * SpecularProfileView[2] * SpecularProfileLight[2], 1.0f);
                         }),
           closures ? SpecularProfileMeanTolerance : SpecularProfileBakedMeanTolerance,
           SpecularProfilePixelTolerance, check);
}

// 거친 확산이 A를 바꾼 비율이 GBuffer 저장과 같은가다.
void CheckRoughDiffuseWall(const LayeredSceneImages& gbuffer, const LayeredSceneImages& images,
                           const char* name, LayeredSceneCheck check) noexcept {
    const Region bare = WallRegion(LayeredSceneDecalCount);
    const Difference change = CompareRegion(bare, images.At(LayeredSceneWall::RoughDiffuse),
                                            ColorsOf(images.At(LayeredSceneWall::SlabA)));
    printf("    scene LS %s changes the slab by %.4f\n", name, change.mean);
    check(change.mean >= RoughDiffuseContrast, "scene LS rough diffuse changes the slab");
    Expect(name, bare,
           CompareRegion(bare, images.At(LayeredSceneWall::RoughDiffuse),
                         [&gbuffer, &images](usize texel) noexcept {
                             const LinearColor lit =
                                 MsaaSceneColor(gbuffer.At(LayeredSceneWall::RoughDiffuse), texel);
                             const LinearColor plain =
                                 MsaaSceneColor(gbuffer.At(LayeredSceneWall::SlabA), texel);
                             const LinearColor base =
                                 MsaaSceneColor(images.At(LayeredSceneWall::SlabA), texel);
                             const auto channel = [](float value, float over,
                                                     float times) noexcept {
                                 return over > 0.0f ? value / over * times : times;
                             };
                             return LinearColor(channel(lit.r, plain.r, base.r),
                                                channel(lit.g, plain.g, base.g),
                                                channel(lit.b, plain.b, base.b), 1.0f);
                         }),
           RoughDiffuseMeanTolerance, RoughDiffusePixelTolerance, check);
}

// decal 사이 띠의 가운데다. 산란과 흐림이 닿는 decal 가장자리와 벽 가장자리를 뺀다.
Region QuietWallRegion() noexcept {
    return Region{"middle of the bare wall", WallDistance, DecalSpacingY * 0.5, WallCenterZ, 15.0,
                  WallHalf.z * 0.5};
}

// MFP 산란(11.1절)과 겉층의 거친 굴절(11.2절)을 끈 프레임과 견준다.
void CheckLayeredScattering(const LayeredSceneImages& images, LayeredSceneCheck check) noexcept {
    const StepContrast sharp = DecalStep(images.At(LayeredSceneWall::ScatterOff));
    const StepContrast scattered = DecalStep(images.At(LayeredSceneWall::Scatter));
    double kept[3] = {};
    bool contrast = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        contrast = contrast && sharp.channels[channel] >= MinimumStep;
        kept[channel] =
            scattered.channels[channel] / math::Max(sharp.channels[channel], MinimumStep);
    }

    printf("    scene LS scattering keeps %.3f %.3f %.3f of the decal step %.3f\n", kept[0],
           kept[1], kept[2], sharp.channels[0]);
    check(contrast, "scene LS decal makes a visible step on the scattering wall");
    check(kept[0] <= BlurredStep && kept[0] < kept[1] && kept[1] < kept[2],
          "scene LS scattering spreads a longer mean free path further");
    check(math::Abs(kept[2] - 1.0) <= SharpStepTolerance,
          "scene LS scattering keeps the step of a tiny mean free path");
    const Region quiet = QuietWallRegion();
    Expect("scattering under even light", quiet,
           CompareRegion(quiet, images.At(LayeredSceneWall::Scatter),
                         ColorsOf(images.At(LayeredSceneWall::ScatterOff))),
           UniformTolerance, PixelTolerance, check);

    const StepContrast clear = DecalStep(images.At(LayeredSceneWall::RoughOff));
    const StepContrast rough = DecalStep(images.At(LayeredSceneWall::Rough));
    const double keptRough = rough.channels[1] / math::Max(clear.channels[1], MinimumCoatedStep);
    printf("    scene LS rough refraction keeps %.3f of the decal step %.3f\n", keptRough,
           clear.channels[1]);
    check(clear.channels[1] >= MinimumCoatedStep && keptRough <= BlurredStep,
          "scene LS thick rough coat blurs the layer below it");
    Expect("rough refraction under even light", quiet,
           CompareRegion(quiet, images.At(LayeredSceneWall::Rough),
                         ColorsOf(images.At(LayeredSceneWall::RoughOff))),
           UniformTolerance, PixelTolerance, check);
    // 얇은 겉층은 흐리지 않고, 나눈 최상층 빛은 그대로 돌아온다. 층이 없는 상자도 그대로다.
    for (uint32 index = 0; index < WallRegionCount; ++index) {
        const Region region = WallRegion(index);
        Expect("rough refraction of a thin coat", region,
               CompareRegion(region, images.At(LayeredSceneWall::CoatRough),
                             ColorsOf(images.At(LayeredSceneWall::Coat))),
               MeanTolerance, PixelTolerance, check);
    }

    const Region box = BoxRegion(LayeredSceneBox::DefaultLit);
    Expect("rough refraction beside a surface without layers", box,
           CompareRegion(box, images.At(LayeredSceneWall::Rough),
                         ColorsOf(images.At(LayeredSceneWall::RoughOff))),
           MeanTolerance, PixelTolerance, check);
}

bool ImagesReady(const LayeredSceneImages& images, bool deferred) noexcept {
    const usize pixels =
        static_cast<usize>(LayeredSceneSize.x) * static_cast<usize>(LayeredSceneSize.y);
    bool ready = true;
    for (const Array<uint8>& wall : images.walls) {
        ready = ready && wall.Size() == pixels * 8;
    }

    for (const Array<uint8>& panel : images.panels) {
        ready = ready && panel.Size() == pixels * 8;
    }

    for (const Array<uint8>& wall : images.gbufferC) {
        ready = ready && wall.Size() == (deferred ? pixels * 4 : 0);
    }

    return ready;
}

// GBuffer C 알파에 담긴 간접 조도다. 비교에 쓰기 쉽게 세 채널에 같은 값을 둔다.
LinearColor SceneIrradiance(const Array<uint8>& gbufferC, usize texel, float preExposure) noexcept {
    constexpr float UnormScale = 1.0f / 255.0f;
    const float value = render::DecodeGBufferIrradiance(
        static_cast<float>(gbufferC[texel * 4 + 3]) * UnormScale, preExposure);
    return LinearColor(value, value, value, 1.0f);
}

// 같은 자리의 간접 조도가 expected(texel)와 같은가다.
template <typename Expected>
void ExpectIrradiance(const char* what, const Region& region, const Array<uint8>& gbufferC,
                      float preExposure, const Expected& expected,
                      LayeredSceneCheck check) noexcept {
    const Difference difference = CompareRegion(
        region,
        [&gbufferC, preExposure](usize texel) noexcept {
            return SceneIrradiance(gbufferC, texel, preExposure);
        },
        expected);
    Expect(what, region, difference, IrradianceMeanTolerance, IrradiancePixelTolerance, check);
}

// 구운 장면에만 있는 관계다: 정적 그림자가 광원마다 자기 채널로 들어가고, 간접 조도가 두 저장에서
// 같으며 closure가 여럿이면 무게 평균이다.
void CheckBakedLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& layered,
                            LayeredSceneCheck check) noexcept {
    check(gbuffer.readsStaticShadows == layered.readsStaticShadows,
          "scene LS reads static shadows with both storages");
    const Region bare = WallRegion(LayeredSceneDecalCount);
    if (layered.readsStaticShadows) {
        double sun = 1.0;
        double point = 0.0;
        double visiblePoint = 1.0;
        const Array<uint8>& lit = layered.At(LayeredSceneWall::SlabA);
        const Array<uint8>& unlit = layered.At(LayeredSceneWall::SlabASky);
        const Array<uint8>& pointLit = layered.At(LayeredSceneWall::SlabAPoint);
        const Difference difference = CompareRegion(
            bare,
            [&](usize texel) noexcept {
                const LinearColor with = MsaaSceneColor(lit, texel);
                const LinearColor without = MsaaSceneColor(unlit, texel);
                sun = math::Min(sun, static_cast<double>((with.r - without.r) / with.r));
                point = math::Max(point, static_cast<double>((with.b - without.b) / with.b));
                const LinearColor visible = MsaaSceneColor(pointLit, texel);
                visiblePoint = math::Min(visiblePoint,
                                         static_cast<double>((visible.b - without.b) / visible.b));
                return with;
            },
            [&unlit](usize texel) noexcept { return MsaaSceneColor(unlit, texel); });
        printf("    scene LS baked lights: the sun adds at least %.4f of the red channel, the "
               "occluded point light at most %.4f of the blue channel and the visible one at least "
               "%.4f, %u pixels\n",
               sun, point, visiblePoint, difference.pixels);
        check(difference.pixels != 0 && sun >= MinimumLightShare,
              "scene LS stationary sun lights the layered wall through its shadow channel");
        check(point <= OccludedTolerance,
              "scene LS stationary point light is occluded by its shadow channel");
        // 광원이 비추지 않아서 0인 것과 구별한다.
        check(difference.pixels != 0 && visiblePoint >= MinimumLightShare,
              "scene LS stationary point light reaches the wall through a visible channel");
    }

    const auto irradianceOf = [](const LayeredSceneImages& images, LayeredSceneWall wall) noexcept {
        return [&image = images.GBufferCOf(wall), preExposure = images.preExposure](
                   usize texel) noexcept { return SceneIrradiance(image, texel, preExposure); };
    };
    for (uint32 index = 0; index < LayeredSceneBoxCount; ++index) {
        // Unlit과 라이트맵이 없는 물체는 간접 조도가 없다.
        const LayeredSceneBox box = static_cast<LayeredSceneBox>(index);
        if (box != LayeredSceneBox::Unlit && box != LayeredSceneBox::ClothUnbaked) {
            ExpectIrradiance("baked irradiance of a shading model", BoxRegion(box),
                             layered.GBufferCOf(LayeredSceneWall::DefaultLit), layered.preExposure,
                             irradianceOf(gbuffer, LayeredSceneWall::DefaultLit), check);
        }
    }

    const LayeredSceneWall singles[] = {LayeredSceneWall::SlabA, LayeredSceneWall::TiltA,
                                        LayeredSceneWall::TiltB, LayeredSceneWall::Profile,
                                        LayeredSceneWall::ProfileB};
    for (const LayeredSceneWall wall : singles) {
        ExpectIrradiance("baked irradiance of a slab", bare, layered.GBufferCOf(wall),
                         layered.preExposure, irradianceOf(gbuffer, wall), check);
    }

    const auto tiltA = irradianceOf(layered, LayeredSceneWall::TiltA);
    const auto tiltB = irradianceOf(layered, LayeredSceneWall::TiltB);
    check(CompareRegion(bare, tiltA, tiltB).mean >= MinimumContrast,
          "scene LS tilted slabs receive different baked irradiance");
    ExpectIrradiance(
        "baked irradiance of two mixed slabs", bare, layered.GBufferCOf(LayeredSceneWall::TiltMix),
        layered.preExposure,
        [&](usize texel) noexcept { return MixColors(tiltA(texel), tiltB(texel), TiltForeground); },
        check);
}

const char* LightingName(LayeredSceneLighting lighting) noexcept {
    switch (lighting) {
    case LayeredSceneLighting::Baked:
        return "baked";
    case LayeredSceneLighting::Rect:
        return "rect";
    default:
        return "dynamic";
    }
}

} // namespace

LayeredSceneImages::LayeredSceneImages(Allocator& allocator) noexcept
    : walls{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
            Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
            Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
            Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
            Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
            Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
            Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)},
      panels{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
             Array<uint8>(allocator), Array<uint8>(allocator)},
      gbufferC{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
               Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
               Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
               Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
               Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
               Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
               Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)} {
    static_assert(LayeredSceneWallCount == 21 && LayeredScenePanelCount == 5,
                  "LayeredSceneImages initializes one image per wall material and panel");
}

LayeredSceneFrame LayeredSceneFrameAt(uint32 read) noexcept {
    constexpr uint32 LitWalls = LayeredSceneWallCount - 1;
    static_assert(static_cast<uint32>(LayeredSceneWall::SlabASky) == LitWalls,
                  "the wall that removes the lights must be drawn last");
    if (read < LitWalls) {
        return LayeredSceneFrame{false, read};
    }

    if (read < LitWalls + LayeredScenePanelCount) {
        return LayeredSceneFrame{true, read - LitWalls};
    }

    return LayeredSceneFrame{false, LitWalls};
}

bool LayeredSceneRoughRefraction(LayeredSceneFrame frame) noexcept {
    const LayeredSceneWall wall = static_cast<LayeredSceneWall>(frame.index);
    return !frame.panel && (wall == LayeredSceneWall::CoatRough || wall == LayeredSceneWall::Rough);
}

bool LayeredSceneRoughDiffuse(LayeredSceneFrame frame) noexcept {
    return !frame.panel &&
           static_cast<LayeredSceneWall>(frame.index) == LayeredSceneWall::RoughDiffuse;
}

render::RenderSpecularProfileSample LayeredSceneSpecularProfile() noexcept {
    render::RenderSpecularProfileSample sample;
    for (uint32 channel = 0; channel < 3; ++channel) {
        sample.view[channel] = SpecularProfileView[channel];
        sample.light[channel] = SpecularProfileLight[channel];
    }

    return sample;
}

render::ViewDesc MakeLayeredSceneView(LayeredSceneRun run, LayeredSceneFrame frame) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = LayeredSceneSize;
    view.bufferSize = LayeredSceneSize;
    view.renderPath = run == LayeredSceneRun::ForwardPlus ? render::RenderPath::ForwardPlus
                                                          : render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.subsurfaceScatteringPass =
        frame.panel || static_cast<LayeredSceneWall>(frame.index) != LayeredSceneWall::ScatterOff;
    return view;
}

render::RenderLightDesc LayeredSceneLight(uint32 index, LayeredSceneLighting lighting) noexcept {
    const bool baked = lighting == LayeredSceneLighting::Baked;
    render::RenderLightDesc desc;
    desc.castShadows = baked;
    if (baked) {
        desc.mobility = render::RenderLightMobility::Stationary;
        desc.castStaticShadows = true;
        desc.precomputedValid = true;
        desc.shadowMapChannel = index == 0 ? BakedSunChannel : BakedPointChannel;
    }

    if (index == 0) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = Vec3d(-1.0, -0.4, 0.6).TryNormalize().Value();
        desc.tangent =
            (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                .TryNormalize()
                .Value();
        desc.color = baked ? BakedSunColor : Vec3d(2.0, 1.9, 1.7);
        return desc;
    }

    desc.position = Vec3d(120.0, 60.0, -60.0);
    desc.attenuationRadius = 2000.0;
    desc.sourceRadius = 3.0f;
    desc.color = baked ? BakedPointColor : Vec3d(60000.0, 65000.0, 70000.0);
    if (lighting == LayeredSceneLighting::Rect) {
        desc.kind = render::RenderLightKind::Rect;
        // direction은 비추는 방향의 반대다.
        desc.direction = (desc.position - RectTarget).TryNormalize().Value();
        desc.tangent =
            (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                .TryNormalize()
                .Value();
        desc.sourceRadius = static_cast<float>(RectHalfWidth);
        desc.sourceLength = static_cast<float>(RectHalfHeight);
        // point의 밝기에 배율을 곱하고 면적으로 나눈 휘도다.
        desc.color = desc.color * (RectBrightness / (0.5 * 4.0 * RectHalfWidth * RectHalfHeight));
    }

    return desc;
}

render::RenderLightDesc LayeredSceneVisiblePoint(LayeredSceneLighting lighting) noexcept {
    render::RenderLightDesc desc = LayeredSceneLight(LayeredScenePointLight, lighting);
    if (lighting == LayeredSceneLighting::Baked) {
        desc.shadowMapChannel = BakedSunChannel;
    }

    return desc;
}

Mat4d LayeredSceneBoxTransform(LayeredSceneBox box) noexcept {
    return Mat4d::Scale(Vec3d(BoxHalf, BoxHalf, BoxHalf) * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(BoxFront(box) + Vec3d(BoxHalf, 0.0, 0.0));
}

Mat4d LayeredSceneWallTransform() noexcept {
    return Mat4d::Scale(WallHalf * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(Vec3d(WallDistance + WallHalf.x, 0.0, WallCenterZ));
}

Mat4d LayeredScenePanelTransform() noexcept {
    constexpr double HalfDepth = PanelGap * 0.25;
    return Mat4d::Scale(Vec3d(HalfDepth, WallHalf.y, WallHalf.z) * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(Vec3d(WallDistance - PanelGap + HalfDepth, 0.0, WallCenterZ));
}

Mat4d LayeredSceneDecalTransform(LayeredSceneDecal decal) noexcept {
    // 법선 decal은 반 바퀴 돌려 광원 반대쪽으로 기울인다. 그래야 가장자리의 단차가 크다.
    const double side = decal == LayeredSceneDecal::NormalRoughness ? -DecalHalf : DecalHalf;
    return Mat4d::Scale(Vec3d(DecalHalfDepth, side, side)) *
           Mat4d::Translation(Vec3d(WallDistance, DecalY(decal), WallCenterZ));
}

void CheckRectLayeredScene(const LayeredSceneImages& point, const LayeredSceneImages& rect,
                           LayeredSceneCheck check) noexcept {
    const bool ready = ImagesReady(point, true) && ImagesReady(rect, true);
    check(ready, "scene LS point and rect light frames read back");
    if (!ready) {
        return;
    }

    bool lit = true;
    for (uint32 index = 0; index < LayeredSceneBoxCount; ++index) {
        const LayeredSceneBox box = static_cast<LayeredSceneBox>(index);
        if (box == LayeredSceneBox::Unlit) {
            continue;
        }

        const Region region = BoxRegion(box);
        const Difference difference =
            CompareRegion(region, rect.walls[0], ColorsOf(point.walls[0]));
        double before = 0.0;
        double after = 0.0;
        for (uint32 channel = 0; channel < 3; ++channel) {
            before += difference.expectedMean[channel];
            after += difference.actualMean[channel];
        }

        const double gain = after > 0.0 ? (after - before) / after : 0.0;
        printf("    scene LS rect light adds %.4f of the brightness of %s, %u pixels\n", gain,
               region.name, difference.pixels);
        lit = lit && difference.pixels != 0 && gain >= MinimumRectGain;
    }

    check(lit, "scene LS rect light lights every lit shading model");
}

void CheckLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& layered,
                       LayeredSceneLighting lighting, LayeredSceneCheck check) noexcept {
    const bool ready = ImagesReady(gbuffer, true) && ImagesReady(layered, true);
    check(ready, "scene LS frames of both storages read back");
    if (!ready) {
        return;
    }

    const bool baked = lighting == LayeredSceneLighting::Baked;
    const bool rect = lighting == LayeredSceneLighting::Rect;
    printf("    scene LS with %s lighting\n", LightingName(lighting));
    // 셰이딩 모델 상자는 모든 프레임이 같은 장면이라 첫 프레임만 본다.
    for (uint32 index = 0; index < LayeredSceneBoxCount; ++index) {
        const LayeredSceneBox box = static_cast<LayeredSceneBox>(index);
        const Region region = BoxRegion(box);
        const bool eye = box == LayeredSceneBox::Eye;
        Expect("layered storage of a shading model", region,
               CompareRegion(region, layered.walls[0], ColorsOf(gbuffer.walls[0])),
               eye ? EyeMeanTolerance : MeanTolerance, eye ? EyePixelTolerance : PixelTolerance,
               check);
    }

    // Rect는 decal이 없는 자리에서 slab 하나인 벽까지만 본다. 섞은 벽의 무게 합은 광원 종류와
    // 무관하다.
    for (uint32 index = rect ? LayeredSceneDecalCount : 0; index < WallRegionCount; ++index) {
        const Region region = WallRegion(index);
        const bool bare = index == LayeredSceneDecalCount;
        const struct {
            LayeredSceneWall wall;
            const char* name;
            bool everywhere;
        } singles[] = {
            {LayeredSceneWall::DefaultLit, "layered storage of a DefaultLit wall", true},
            {LayeredSceneWall::SlabA, "layered storage of a dielectric slab", true},
            {LayeredSceneWall::SlabB, "layered storage of a metal slab", true},
            {LayeredSceneWall::TiltA, "layered storage of a tilted slab", true},
            {LayeredSceneWall::TiltB, "layered storage of an oppositely tilted slab", true},
            // 산란이 decal 경계를 번지게 한다.
            {LayeredSceneWall::Profile, "layered storage of a scattering slab", false},
            {LayeredSceneWall::ProfileB, "layered storage of another scattering slab", false}};
        for (const auto& single : singles) {
            // GBuffer 저장의 decal은 base pass 뒤에 GBuffer를 바꾸므로 구운 확산에는 들어가지
            // 않는다. 다층 저장의 DBuffer decal은 들어간다.
            if (bare || (single.everywhere && !baked)) {
                const Difference difference = CompareRegion(region, layered.At(single.wall),
                                                            ColorsOf(gbuffer.At(single.wall)));
                Expect(single.name, region, difference, MeanTolerance, PixelTolerance, check);
                if (bare) {
                    PrintChannels(difference);
                }
            }
        }

        if (!rect) {
            CheckLayeredWalls(layered, index, check);
        }
    }

    if (rect) {
        return;
    }

    if (baked) {
        CheckBakedLayeredScene(gbuffer, layered, check);
        return;
    }

    CheckLayeredScattering(layered, check);
    CheckRoughDiffuseWall(gbuffer, layered, "rough diffuse in layered storage", check);
    CheckGlintWall(gbuffer, false, "GBuffer", check);
    CheckGlintWall(layered, true, "layered", check);
    CheckSpecularProfileWall(gbuffer, false, "GBuffer", check);
    CheckSpecularProfileWall(layered, true, "layered", check);
}

void CheckForwardLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& forward,
                              LayeredSceneLighting lighting, bool closures, bool dualSource,
                              LayeredSceneCheck check) noexcept {
    const bool ready = ImagesReady(gbuffer, true) && ImagesReady(forward, false);
    check(ready, "scene LS Forward+ frames read back");
    if (!ready) {
        return;
    }

    // decal은 두 경로의 섞는 식이 달라 decal이 없는 자리만 GBuffer 저장과 견준다. 구운 장면의
    // 금속은 거의 환경 반사뿐이라 반사 근사식의 차가 그대로 남으므로 뺀다. 정적 그림자를 한 경로만
    // 읽는 장치도 견주지 않는다.
    const bool baked = lighting == LayeredSceneLighting::Baked;
    printf("    scene LS Forward+ with %s lighting\n", LightingName(lighting));
    const Region bare = WallRegion(LayeredSceneDecalCount);
    const struct {
        LayeredSceneWall wall;
        const char* name;
        double meanTolerance;
        double pixelTolerance;
        bool metal;
    } singles[] = {
        {LayeredSceneWall::SlabA, "Forward+ dielectric slab", MeanTolerance, PixelTolerance, false},
        {LayeredSceneWall::SlabB, "Forward+ metal slab", ForwardMetalMeanTolerance,
         ForwardMetalPixelTolerance, true}};
    for (const auto& single : singles) {
        if (baked && (single.metal || gbuffer.readsStaticShadows != forward.readsStaticShadows)) {
            continue;
        }

        Expect(single.name, bare,
               CompareRegion(bare, forward.At(single.wall), ColorsOf(gbuffer.At(single.wall))),
               single.meanTolerance, single.pixelTolerance, check);
    }

    if (lighting == LayeredSceneLighting::Rect) {
        return;
    }

    if (closures) {
        for (uint32 index = 0; index < WallRegionCount; ++index) {
            CheckLayeredWalls(forward, index, check);
        }
    }

    if (baked) {
        return;
    }

    CheckRoughDiffuseWall(gbuffer, forward, "Forward+ rough diffuse", check);
    CheckGlintWall(forward, closures, "Forward+", check);
    CheckSpecularProfileWall(forward, closures, "Forward+", check);

    const Array<uint8>& background = forward.At(LayeredScenePanel::Background);
    const auto glass = [&background](double coverage, bool colored) noexcept {
        return [&background, coverage, colored](usize texel) noexcept {
            const double path = 1.0 / PanelNoV(texel);
            ChannelValues multiply;
            for (uint32 channel = 0; channel < 3; ++channel) {
                multiply[channel] =
                    1.0 - coverage +
                    coverage * platform::PlatformMath::Pow(GlassTransmittance[channel], path);
            }

            return Composite(MsaaSceneColor(background, texel), multiply,
                             LinearColor(0.0f, 0.0f, 0.0f, 0.0f), colored);
        };
    };
    Expect("volume slab that colors the wall behind it", bare,
           CompareRegion(bare, forward.At(LayeredScenePanel::ColoredGlass), glass(1.0, dualSource)),
           MeanTolerance, PixelTolerance, check);
    Expect(
        "half covering volume slab with grey transmittance", bare,
        CompareRegion(bare, forward.At(LayeredScenePanel::GreyGlass), glass(PanelCoverage, false)),
        MeanTolerance, PixelTolerance, check);
    // 판의 발광은 벽의 발광과 같으므로 배경 화소가 곧 더하는 빛이다.
    Expect("unlit transmittance over the wall behind it", bare,
           CompareRegion(bare, forward.At(LayeredScenePanel::UnlitTransmittance),
                         [&background, dualSource](usize texel) noexcept {
                             const LinearColor behind = MsaaSceneColor(background, texel);
                             return Composite(behind, UnlitTransmittance, behind, dualSource);
                         }),
           MeanTolerance, PixelTolerance, check);
    const Array<uint8>& slab = forward.At(LayeredSceneWall::SlabA);
    Expect("half covering lit slab", bare,
           CompareRegion(bare, forward.At(LayeredScenePanel::HalfLit),
                         [&background, &slab](usize texel) noexcept {
                             const LinearColor behind = MsaaSceneColor(background, texel);
                             const LinearColor lit = MsaaSceneColor(slab, texel);
                             const float share = static_cast<float>(PanelCoverage);
                             return LinearColor(behind.r + (lit.r - behind.r) * share,
                                                behind.g + (lit.g - behind.g) * share,
                                                behind.b + (lit.b - behind.b) * share, 1.0f);
                         }),
           MeanTolerance, PixelTolerance, check);
}

} // namespace sandbox
