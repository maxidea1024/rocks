#include "DepthOfFieldGatherSelfTest.h"

#include "DepthOfFieldGatherReference.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGather.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/RenderView.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using dof_test::GatherPath;
using dof_test::GatherPixel;
using dof_test::GatherSource;
using post_test::Image;
using Kind = render::DepthOfFieldGatherKind;
using LutFormat = render::DepthOfFieldBokehLutFormat;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s depth of field gather (%s): %s\n", backendName, caseName, what);
    }
}

// view 크기다. gather는 96 × 64(타일 12 × 8)이고, upsampling 입력은 그 1.5배다.
constexpr IntVec2 ViewSize(192, 128);
constexpr IntVec2 UpsampledOutput(288, 192);
constexpr float NearPlane = 10.0f;
constexpr float FocusDistance = 200.0f;
constexpr float Fstop = 0.025f;
// 흐림 반경 상한(화면 폭 비율)이다. 장면의 CoC는 모두 이보다 작다.
constexpr float MaxRadius = 0.2f;
constexpr double PlainColor[4] = {0.5, 2.0, 0.25, 0.75};
constexpr uint32 MaxMips = static_cast<uint32>(render::MaxDepthOfFieldMipCount);
constexpr uint32 LayerCount = 4;
// 반올림에 따라 다른 표본을 고를 수 있는 픽셀이 실제로 어긋나도 되는 비율이다.
constexpr double AmbiguousMismatchLimit = 0.05;

// 화면 가운데를 보는 방향으로 좁아지는 소용돌이다. 가운데 사각형은 그대로다.
void RadialPetzval(render::PostDepthOfFieldSettings& lens) noexcept {
    lens.petzvalBokeh = 3.0f;
    lens.petzvalBokehFalloff = 1.5f;
    lens.petzvalExclusionBoxExtents[0] = 0.25f;
    lens.petzvalExclusionBoxExtents[1] = 0.125f;
    lens.petzvalExclusionBoxRadius = 0.5f;
}

void TangentialPetzval(render::PostDepthOfFieldSettings& lens) noexcept {
    lens.petzvalBokeh = -4.0f;
}

struct Case {
    const char* label;
    int32 accumulatorQuality;
    int32 ringCount;
    int32 postfilter;
    int32 backgroundCompositing;
    // 0이면 원, 1이면 곧은 날, 2면 둥근 날이다.
    int32 shape;
    int32 bladeCount;
    float squeeze;
    bool alpha;
    bool upsampled;
    // 모든 픽셀이 같은 색이다. 층의 색도 그 색이어야 한다.
    bool plainColor;
    Kind foreground;
    Kind background;
    // 렌즈 효과를 더한다(null이면 없다).
    void (*effects)(render::PostDepthOfFieldSettings& lens) noexcept = nullptr;
};

constexpr Case Cases[] = {
    {"high, circle", 1, 5, 1, 2, 0, 5, 1.0f, false, false, false, Kind::Foreground,
     Kind::Background},
    {"low, straight blades, squeezed", 0, 4, 2, 0, 1, 5, 1.5f, false, false, false,
     Kind::ForegroundLow, Kind::BackgroundLow},
    {"cinematic, rounded blades, alpha", 2, 3, 1, 2, 2, 6, 1.0f, true, false, false,
     Kind::Foreground, Kind::BackgroundCinematic},
    {"low, circle, alpha", 0, 3, 2, 1, 0, 5, 0.75f, true, false, false, Kind::ForegroundLow,
     Kind::BackgroundLow},
    {"cinematic, squeezed circle, upsampled input", 2, 5, 0, 2, 0, 5, 1.25f, false, true, false,
     Kind::Foreground, Kind::BackgroundCinematic},
    {"high, straight blades, alpha, upsampled input", 1, 3, 1, 2, 1, 7, 1.0f, true, true, false,
     Kind::Foreground, Kind::Background},
    {"high, circle, radial petzval", 1, 5, 1, 2, 0, 5, 1.0f, false, false, false, Kind::Foreground,
     Kind::Background, &RadialPetzval},
    {"cinematic, squeezed blades, alpha, tangential petzval", 2, 4, 1, 2, 1, 5, 1.5f, true, false,
     false, Kind::Foreground, Kind::BackgroundCinematic, &TangentialPetzval},
    {"low, upsampled input, petzval in the small layers", 0, 4, 1, 0, 0, 5, 1.0f, false, true,
     false, Kind::ForegroundLow, Kind::BackgroundLow, &TangentialPetzval},
    {"plain color, high, rounded blades", 1, 5, 1, 2, 2, 5, 1.0f, false, false, true,
     Kind::Foreground, Kind::Background},
    {"plain color, low, alpha", 0, 4, 0, 0, 0, 5, 1.0f, true, false, true, Kind::ForegroundLow,
     Kind::BackgroundLow},
    {"plain color, cinematic, alpha", 2, 3, 2, 2, 1, 5, 1.0f, true, false, true, Kind::Foreground,
     Kind::BackgroundCinematic}};

struct LayerImages {
    explicit LayerImages(Allocator& allocator) noexcept
        : color(allocator), alpha(allocator), filteredColor(allocator), filteredAlpha(allocator) {
    }

    // gather 결과와, 그것을 계획의 방식으로 거른 결과(전경·배경만)다.
    Image color;
    Image alpha;
    Image filteredColor;
    Image filteredAlpha;
};

struct Outputs {
    explicit Outputs(Allocator& allocator) noexcept
        : inputColor(allocator), inputCoc(allocator),
          reducedColor{Image(allocator), Image(allocator), Image(allocator), Image(allocator)},
          reducedCoc{Image(allocator), Image(allocator), Image(allocator), Image(allocator)},
          tileForeground(allocator), tileBackground(allocator), edgeFactor(allocator),
          pixelToCoc(allocator), gatherOffset(allocator),
          layers{LayerImages(allocator), LayerImages(allocator), LayerImages(allocator),
                 LayerImages(allocator)},
          occlusion(allocator) {
    }

    Image inputColor;
    Image inputCoc;
    Image reducedColor[MaxMips];
    Image reducedCoc[MaxMips];
    Image tileForeground;
    Image tileBackground;
    Image edgeFactor;
    Image pixelToCoc;
    Image gatherOffset;
    // 전경, 구멍 메움, 약한 흐림, 배경 순서다.
    LayerImages layers[LayerCount];
    Image occlusion;
};

// 입력 픽셀의 CoC다. 위치는 gather 픽셀(96 × 64) 기준이다: 왼쪽은 고른 배경 흐림, 오른쪽 위는 고른
// 전경 흐림, 가운데는 약한 흐림의 경사와 얇은 전경, 아래는 배경 경사와 초점이 맞은 바닥이다.
float SceneCoc(float x, float y) noexcept {
    if (x < 40.0f) {
        return 10.0f;
    }

    if (x < 56.0f) {
        const bool thin = static_cast<int32>(x) % 13 == 5 && y < 32.0f;
        return thin ? -6.0f : (x - 48.0f) * 0.4375f;
    }

    if (y < 40.0f) {
        return -9.0f;
    }

    if (y < 46.0f) {
        return (x - 56.0f) * 0.25f;
    }

    return 0.0f;
}

double SceneColor(int32 x, int32 y, uint32 channel) noexcept {
    switch (channel) {
    case 0:
        return 0.25 * ((x * 3 + y) % 8);
    case 1:
        return 1.0 + 0.125 * (y % 8);
    case 2:
        return 0.0625 * ((x + y * 5) % 16);
    default:
        return 0.125 * ((x + y) % 9);
    }
}

bool BuildInput(const render::DepthOfFieldPlan& plan, bool plainColor, Outputs& out) noexcept {
    const IntVec2 size = plan.preprocessSize;
    if (!out.inputColor.Resize(size, true) || (plan.alpha && !out.inputCoc.Resize(size, false))) {
        return false;
    }

    const float scaleX = static_cast<float>(plan.gatherSize.x) / static_cast<float>(size.x);
    const float scaleY = static_cast<float>(plan.gatherSize.y) / static_cast<float>(size.y);
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float sceneX = (static_cast<float>(x) + 0.5f) * scaleX;
            const float sceneY = (static_cast<float>(y) + 0.5f) * scaleY;
            // 고른 흐림 타일 안에는 밝은 점이 없다(하드웨어 bilinear의 소수점 자릿수 오차가
            // 커진다).
            const bool spot = sceneX >= 40.0f && (x * 7 + y * 11) % 61 == 0 &&
                              (sceneX < 56.0f || sceneY >= 40.0f);
            for (uint32 channel = 0; channel < 4; ++channel) {
                double value = SceneColor(x, y, channel);
                value = spot && channel < 3 ? 24.0 : value;
                out.inputColor.Set(x, y, channel,
                                   static_cast<float>(plainColor ? PlainColor[channel] : value));
            }

            const float coc = SceneCoc(sceneX, sceneY) / scaleX;
            if (plan.alpha) {
                out.inputCoc.Set(x, y, 0, coc);
            } else {
                out.inputColor.Set(x, y, 3, coc);
            }
        }
    }

    return true;
}

struct Context {
    graphics::Device& device;
    Allocator& allocator;
    render::ShaderSet& set;
    const render::DepthOfFieldShaders& opened;
    const render::DepthOfFieldPlan& plan;
    const render::DepthOfFieldBokehModel& bokeh;
    Outputs& out;
};

void CheckRejectedInputs(const Context& context, render::RenderGraph& graph,
                         render::PipelineCache& cache,
                         const render::DepthOfFieldGatherInputs& inputs) noexcept {
    const auto rejects = [&](const render::DepthOfFieldGatherInputs& bad) noexcept {
        auto added =
            render::AddDepthOfFieldGatherPasses(graph, cache, context.set, context.opened, bad);
        return !added && added.Error() == ErrorCode::InvalidArgument;
    };
    render::DepthOfFieldPlan disabled = context.plan;
    disabled.enabled = false;
    render::DepthOfFieldPlan otherAlpha = context.plan;
    otherAlpha.alpha = !otherAlpha.alpha;
    render::DepthOfFieldGatherInputs bad[4] = {inputs, inputs, inputs, inputs};
    bad[0].plan = &disabled;
    bad[1].plan = &otherAlpha;
    bad[2].tiles.background = render::GraphTexture{};
    bad[3].bokeh = nullptr;
    bool rejected = true;
    for (const render::DepthOfFieldGatherInputs& entry : bad) {
        rejected &= rejects(entry);
    }

    auto lut = render::AddDepthOfFieldBokehLutPasses(graph, cache, context.set, context.opened,
                                                     disabled, context.bokeh);
    rejected &= !lut && lut.Error() == ErrorCode::InvalidArgument;
    Check(rejected, "incomplete gather inputs are rejected with InvalidArgument");
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const render::DepthOfFieldPlan& plan = context.plan;
    Outputs& out = context.out;
    render::DepthOfFieldTexture preprocess;
    if (!post_test::Upload(graph, context.allocator, out.inputColor, "DepthOfFieldTestInput",
                           preprocess.color) ||
        (plan.alpha && !post_test::Upload(graph, context.allocator, out.inputCoc,
                                          "DepthOfFieldTestInputCoc", preprocess.coc))) {
        return false;
    }

    auto tiles = render::AddDepthOfFieldTilePasses(graph, cache, context.set, context.opened, plan,
                                                   preprocess);
    auto reduced = render::AddDepthOfFieldReducePasses(graph, context.device, cache, context.set,
                                                       context.opened, plan, preprocess);
    auto luts = render::AddDepthOfFieldBokehLutPasses(graph, cache, context.set, context.opened,
                                                      plan, context.bokeh);
    if (!tiles || !reduced || !luts) {
        return false;
    }

    render::DepthOfFieldGatherInputs inputs;
    inputs.plan = &plan;
    inputs.bokeh = &context.bokeh;
    inputs.reduced = reduced.Value();
    inputs.tiles = tiles.Value().dilated;
    inputs.luts = luts.Value();
    CheckRejectedInputs(context, graph, cache, inputs);

    // 거르기 전 결과를 보려고 잡음을 지우지 않는 계획으로 한 번 더 모은다.
    render::DepthOfFieldPlan unfiltered = plan;
    unfiltered.postfilter = render::DepthOfFieldPostfilter::None;
    render::DepthOfFieldGatherInputs unfilteredInputs = inputs;
    unfilteredInputs.plan = &unfiltered;
    auto gathered = render::AddDepthOfFieldGatherPasses(graph, cache, context.set, context.opened,
                                                        unfilteredInputs);
    auto filtered =
        render::AddDepthOfFieldGatherPasses(graph, cache, context.set, context.opened, inputs);
    if (!gathered || !filtered) {
        return false;
    }

    const IntVec2 tileCount = plan.TileCount();
    const IntVec2 reducedSize = plan.ReducedSize();
    constexpr int32 LutSide = static_cast<int32>(render::DepthOfFieldBokehLutSize);
    const IntVec2 lutSize(LutSide, LutSide);
    bool added =
        captures.Add(tiles.Value().dilated.foreground, out.tileForeground, tileCount, true);
    added &= captures.Add(tiles.Value().dilated.background, out.tileBackground, tileCount, true);
    added &= captures.Add(luts.Value().edgeFactor, out.edgeFactor, lutSize, true);
    added &= captures.Add(luts.Value().pixelToCoc, out.pixelToCoc, lutSize, true);
    added &= captures.Add(luts.Value().gatherOffset, out.gatherOffset, lutSize, true);
    for (uint32 mip = 0; mip < static_cast<uint32>(plan.mipCount); ++mip) {
        const IntVec2 size(reducedSize.x >> mip, reducedSize.y >> mip);
        added &= captures.Add(reduced.Value().color, out.reducedColor[mip], size, true, mip);
        added &= captures.Add(reduced.Value().coc, out.reducedCoc[mip], size, false, mip);
    }

    const render::DepthOfFieldGatherLayers& plain = gathered.Value();
    const render::DepthOfFieldGatherLayers& smooth = filtered.Value();
    const render::DepthOfFieldLayer* plainLayers[] = {&plain.foreground, &plain.holeFilling,
                                                      &plain.slightOutOfFocus, &plain.background};
    const render::DepthOfFieldLayer* smoothLayers[] = {&smooth.foreground, nullptr, nullptr,
                                                       &smooth.background};
    for (uint32 index = 0; index < LayerCount; ++index) {
        LayerImages& images = out.layers[index];
        added &= captures.Add(plainLayers[index]->color, images.color, plan.gatherSize, true);
        added &= captures.Add(plainLayers[index]->alpha, images.alpha, plan.gatherSize, true);
        if (smoothLayers[index] != nullptr) {
            added &= captures.Add(smoothLayers[index]->color, images.filteredColor, plan.gatherSize,
                                  true);
            added &= captures.Add(smoothLayers[index]->alpha, images.filteredAlpha, plan.gatherSize,
                                  true);
        }
    }

    added &= captures.Add(plain.backgroundOcclusion, out.occlusion, plan.gatherSize, true);
    return added;
}

// LUT 하나의 texel마다 도형에서 잰 값과 견준다.
template <typename Expected>
void CompareLut(const Image& lut, const char* what, Expected expected) noexcept {
    constexpr int32 Side = static_cast<int32>(render::DepthOfFieldBokehLutSize);
    uint32 mismatches = 0;
    for (int32 y = 0; y < Side; ++y) {
        for (int32 x = 0; x < Side; ++x) {
            double actual = 0.0;
            double wanted = 0.0;
            expected(x, y, actual, wanted);
            if (math::Abs(actual - wanted) > 2.0e-3 + 2.0e-3 * math::Abs(wanted) &&
                ++mismatches <= 4) {
                printf("    %s %s (%d, %d): GPU %.6g CPU %.6g\n", caseName, what, x, y, actual,
                       wanted);
            }
        }
    }

    Check(lut.Present() && mismatches == 0, what);
}

void CheckLuts(const Outputs& out, const render::DepthOfFieldPlan& plan,
               const render::DepthOfFieldBokehModel& bokeh) noexcept {
    const bool shaped = bokeh.shape != render::DepthOfFieldBokehShape::Circle;
    Check(out.edgeFactor.Present() == (shaped && (plan.recombineBokeh || plan.scatterBokeh)) &&
              out.pixelToCoc.Present() == (shaped && plan.recombineBokeh) &&
              out.gatherOffset.Present() == (shaped && plan.gatherBokeh),
          "the bokeh LUTs exist for the passes that read them only");
    if (!shaped || !out.edgeFactor.Present() || !out.pixelToCoc.Present() ||
        !out.gatherOffset.Present()) {
        return;
    }

    constexpr int32 Side = static_cast<int32>(render::DepthOfFieldBokehLutSize);
    constexpr int32 Center = Side / 2;
    CompareLut(out.edgeFactor, "the edge factor LUT holds the distance to the blade edge",
               [&](int32 x, int32 y, double& actual, double& wanted) noexcept {
                   const double directionX = x + 0.5 - (x >= Center ? Side : 0);
                   const double directionY = y + 0.5 - (y >= Center ? Side : 0);
                   actual = out.edgeFactor.At(x, y, 0);
                   wanted = dof_test::BokehEdgeDistance(bokeh, math::Atan2(directionY, directionX));
               });
    CompareLut(out.pixelToCoc, "the pixel to CoC LUT holds the CoC radius that reaches the pixel",
               [&](int32 x, int32 y, double& actual, double& wanted) noexcept {
                   const double kernelX = (x - Center) * double{bokeh.squeeze};
                   const double kernelY = y - Center;
                   const double reach = math::Sqrt(kernelX * kernelX + kernelY * kernelY);
                   actual = out.pixelToCoc.At(x, y, 0);
                   wanted =
                       reach > 0.0
                           ? 0.5 * reach /
                                 dof_test::BokehEdgeDistance(bokeh, math::Atan2(kernelY, kernelX))
                           : 0.0;
               });
    // 표본은 bokeh를 점대칭한 도형의 모서리 위에 있다.
    CompareLut(out.gatherOffset, "the gather offsets lie on the mirrored blade edge",
               [&](int32 x, int32 y, double& actual, double& wanted) noexcept {
                   const double offsetX = out.gatherOffset.At(x, y, 0) * double{bokeh.squeeze};
                   const double offsetY = out.gatherOffset.At(x, y, 1);
                   const int32 ring = math::Max(math::Abs(x - Center), math::Abs(y - Center));
                   actual = math::Sqrt(offsetX * offsetX + offsetY * offsetY);
                   wanted = ring > 0 ? ring * dof_test::BokehEdgeDistance(
                                                  bokeh, math::Atan2(-offsetY, -offsetX))
                                     : 0.0;
               });

    // 고리 하나를 정사각 자리 순서로 돌면 각이 늘 늘고, 표본 사이가 고르다.
    bool ordered = true;
    for (int32 ring = 1; ring <= render::MaxDepthOfFieldRingCount; ++ring) {
        const double even = math::TwoPi<double> / (8.0 * ring);
        double previous = 0.0;
        double total = 0.0;
        for (int32 index = 0; index <= 8 * ring; ++index) {
            const int32 side = index / (2 * ring) % 4;
            const int32 along = index % (2 * ring);
            // (ring, 0)에서 시작해 반시계로 도는 자리다.
            const IntVec2 turned =
                along < ring ? IntVec2(ring, along) : IntVec2(2 * ring - along, ring);
            const IntVec2 turns[4] = {turned, IntVec2(-turned.y, turned.x),
                                      IntVec2(-turned.x, -turned.y), IntVec2(turned.y, -turned.x)};
            const IntVec2 at = turns[side];
            const double angle = math::Atan2(
                double{out.gatherOffset.At(Center + at.x, Center + at.y, 1)},
                out.gatherOffset.At(Center + at.x, Center + at.y, 0) * double{bokeh.squeeze});
            if (index > 0) {
                const double gap = math::UnwindRadians(angle - previous);
                ordered &= gap > 0.4 * even && gap < 1.8 * even;
                total += gap;
            }

            previous = angle;
        }

        ordered &= math::Abs(total - math::TwoPi<double>) < 1.0e-2;
    }

    Check(ordered, "every ring of the gather offsets turns once with even gaps");
}

// 층 하나의 대조 결과다.
struct LayerStatistics {
    uint32 skipped = 0;
    uint32 fast = 0;
    uint32 full = 0;
    uint32 densityChanges[4] = {};
    uint32 mismatches = 0;
    uint32 ambiguousMismatches = 0;
    uint32 filledHoles = 0;
};

LayerStatistics CompareLayer(const Outputs& out, const render::DepthOfFieldPlan& plan,
                             const GatherSource& source, const LayerImages& images,
                             const char* what) noexcept {
    LayerStatistics statistics;
    const bool slight = source.kind == Kind::SlightOutOfFocus;
    const bool occludes =
        source.kind == Kind::Background || source.kind == Kind::BackgroundCinematic;
    const bool separateAlpha = plan.alpha && !slight;
    Check(images.color.Present() && images.alpha.Present() == separateAlpha,
          "the layer textures match the alpha mode");
    if (!images.color.Present() || images.alpha.Present() != separateAlpha) {
        return statistics;
    }

    for (int32 y = 0; y < plan.gatherSize.y; ++y) {
        for (int32 x = 0; x < plan.gatherSize.x; ++x) {
            const GatherPixel expected = dof_test::GatherReference(source, IntVec2(x, y));
            // 빠른 갈래와 LUT 표본은 하드웨어 bilinear라 소수점 자릿수(8 bit)만큼 더 어긋난다.
            const bool filtered =
                expected.path == GatherPath::Fast || (slight && source.bokehLut != nullptr);
            const double tolerance = filtered ? 2.0e-2 : 6.0e-3;
            double worst = 0.0;
            double worstActual = 0.0;
            double worstExpected = 0.0;
            const auto expect = [&](double actual, double wanted) noexcept {
                const double excess =
                    math::Abs(actual - wanted) - tolerance * (1.0 + math::Abs(wanted));
                // NaN도 어긋난 것이다.
                if (!(excess <= worst)) {
                    worst = math::IsFinite(excess) ? excess : 1.0e9;
                    worstActual = actual;
                    worstExpected = wanted;
                }
            };
            for (uint32 channel = 0; channel < (separateAlpha ? 4u : 3u); ++channel) {
                expect(images.color.At(x, y, channel), expected.color[channel]);
            }

            expect(separateAlpha ? images.alpha.At(x, y, 0) : images.color.At(x, y, 3),
                   expected.alpha);
            if (occludes) {
                expect(out.occlusion.At(x, y, 0), expected.occlusion[0]);
                expect(out.occlusion.At(x, y, 1), expected.occlusion[1]);
            }

            statistics.skipped += expected.path == GatherPath::Skipped ? 1u : 0u;
            statistics.fast += expected.path == GatherPath::Fast ? 1u : 0u;
            statistics.full += expected.path == GatherPath::Full ? 1u : 0u;
            statistics.filledHoles +=
                source.kind == Kind::ForegroundHoleFilling && expected.alpha < 1.0 ? 1u : 0u;
            ++statistics.densityChanges[expected.densityChanges];
            if (worst <= 0.0) {
                continue;
            }

            if (expected.ambiguous) {
                ++statistics.ambiguousMismatches;
            } else if (++statistics.mismatches <= 4) {
                printf("    %s %s (%d, %d) path %u changes %u uncertainty %.4g: GPU %.6g CPU "
                       "%.6g\n",
                       caseName, what, x, y, static_cast<uint32>(expected.path),
                       expected.densityChanges, expected.uncertainty, worstActual, worstExpected);
            }
        }
    }

    const double pixels =
        static_cast<double>(plan.gatherSize.x) * static_cast<double>(plan.gatherSize.y);
    const bool fewAmbiguous = statistics.ambiguousMismatches <= AmbiguousMismatchLimit * pixels;
    if (!fewAmbiguous) {
        printf("    %s %s: %u ambiguous pixels differ\n", caseName, what,
               statistics.ambiguousMismatches);
    }

    Check(statistics.mismatches == 0, what);
    Check(fewAmbiguous, "few ambiguous pixels differ from the CPU reference");
    return statistics;
}

// 3 × 3 이웃의 채널별 중앙값이나 최댓값이다. 최댓값은 모을 것이 없는 타일을 0으로 둔다.
void ComparePostfilter(const Image& input, const Image& output, const Image& tile, bool foreground,
                       render::DepthOfFieldPostfilter method) noexcept {
    if (method == render::DepthOfFieldPostfilter::None || !input.Present()) {
        return;
    }

    const bool maximum = method == render::DepthOfFieldPostfilter::Maximum;
    const IntVec2 size = input.Size();
    uint32 mismatches = output.Present() ? 0u : 1u;
    for (int32 y = 0; output.Present() && y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float reach =
                tile.At(x / render::DepthOfFieldTileSize, y / render::DepthOfFieldTileSize, 0);
            const bool skipped = maximum && (foreground ? -reach : reach) <= 2.0f;
            for (uint32 channel = 0; channel < 4; ++channel) {
                float values[9] = {};
                for (int32 index = 0; index < 9; ++index) {
                    const int32 atX = math::Clamp(x + index % 3 - 1, 0, size.x - 1);
                    const int32 atY = math::Clamp(y + index / 3 - 1, 0, size.y - 1);
                    float value = input.At(atX, atY, channel);
                    // 작은 값부터 놓는다.
                    for (int32 slot = 0; slot < index; ++slot) {
                        if (value < values[slot]) {
                            const float larger = values[slot];
                            values[slot] = value;
                            value = larger;
                        }
                    }

                    values[index] = value;
                }

                const float expected = skipped ? 0.0f : values[maximum ? 8 : 4];
                if (output.At(x, y, channel) != expected && ++mismatches <= 4) {
                    printf("    %s postfilter (%d, %d) channel %u: GPU %.6g CPU %.6g\n", caseName,
                           x, y, channel, double{output.At(x, y, channel)}, double{expected});
                }
            }
        }
    }

    Check(mismatches == 0, "the postfilter picks the median or maximum of nine neighbors");
}

// 고른 색 입력의 층은 덮은 정도를 곱한 그 색이다.
void CheckPlainLayers(const Outputs& out, const render::DepthOfFieldPlan& plan) noexcept {
    const uint32 channels = plan.alpha ? 4 : 3;
    uint32 mismatches = 0;
    uint32 covered[LayerCount] = {};
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        const LayerImages& images = out.layers[layer];
        const bool slight = layer == 2;
        const bool separateAlpha = plan.alpha && !slight;
        if (!images.color.Present() || images.alpha.Present() != separateAlpha) {
            ++mismatches;
            continue;
        }

        for (int32 y = 0; y < plan.gatherSize.y; ++y) {
            for (int32 x = 0; x < plan.gatherSize.x; ++x) {
                const double alpha =
                    separateAlpha ? images.alpha.At(x, y, 0) : images.color.At(x, y, 3);
                // 전경은 × 알파, 구멍 메움은 × (1 − 투과), 약한 흐림과 배경은 모은 것이 있으면
                // 그대로다.
                double coverage = layer == 1 ? 1.0 - alpha : alpha;
                if (slight) {
                    coverage = images.color.At(x, y, 0) > 0.0f ? 1.0 : 0.0;
                }

                covered[layer] += coverage > 0.0 ? 1u : 0u;
                for (uint32 channel = 0; channel < (slight ? 3u : channels); ++channel) {
                    // 알파 view의 색 알파는 입력 밉에서 투과가 불투명도로 바뀐다.
                    const double color = channel == 3 ? 1.0 - PlainColor[3] : PlainColor[channel];
                    const double actual = images.color.At(x, y, channel);
                    if (math::Abs(actual - color * coverage) > 4.0e-3 * (1.0 + color) &&
                        ++mismatches <= 4) {
                        printf("    %s layer %u (%d, %d) channel %u: %.6g, expected %.6g\n",
                               caseName, layer, x, y, channel, actual, color * coverage);
                    }
                }
            }
        }
    }

    Check(mismatches == 0, "a plain color input stays plain in every layer");
    Check(covered[0] > 0 && covered[1] > 0 && covered[2] > 0 && covered[3] > 0,
          "every layer of the plain color input covers some pixels");
}

void CheckLayers(const Case& entry, const Outputs& out, const render::DepthOfFieldPlan& plan,
                 const render::DepthOfFieldBokehModel& bokeh) noexcept {
    GatherSource source;
    source.plan = &plan;
    source.squeeze = bokeh.squeeze;
    source.tileForeground = &out.tileForeground;
    source.tileBackground = &out.tileBackground;
    for (int32 mip = 0; mip < plan.mipCount; ++mip) {
        source.color[mip] = &out.reducedColor[mip];
        source.coc[mip] = plan.alpha ? &out.reducedCoc[mip] : nullptr;
    }

    const Image* gatherLut = out.gatherOffset.Present() ? &out.gatherOffset : nullptr;
    source.kind = entry.foreground;
    source.bokehLut = gatherLut;
    const LayerStatistics foreground =
        CompareLayer(out, plan, source, out.layers[0], "the foreground layer equals the reference");
    source.kind = Kind::ForegroundHoleFilling;
    source.bokehLut = nullptr;
    const LayerStatistics holes = CompareLayer(out, plan, source, out.layers[1],
                                               "the hole filling layer equals the reference");
    source.kind = Kind::SlightOutOfFocus;
    source.bokehLut = out.edgeFactor.Present() ? &out.edgeFactor : nullptr;
    const LayerStatistics slight = CompareLayer(
        out, plan, source, out.layers[2], "the slight out of focus layer equals the reference");
    source.kind = entry.background;
    source.bokehLut = gatherLut;
    const LayerStatistics background =
        CompareLayer(out, plan, source, out.layers[3], "the background layer equals the reference");
    Check(foreground.skipped > 0 && foreground.fast > 0 && foreground.full > 0 &&
              background.skipped > 0 && background.fast > 0 && background.full > 0,
          "the scene has skipped, uniform and mixed tiles in both blurred layers");
    Check(holes.skipped > 0 && holes.filledHoles > 0 && slight.skipped > 0 && slight.full > 0,
          "the scene has hole filling and slightly blurred tiles");
    Check(background.densityChanges[1] + background.densityChanges[2] +
                  background.densityChanges[3] >
              0,
          "some background kernels shrink toward smaller blurs");
    const bool occludes =
        entry.background == Kind::Background || entry.background == Kind::BackgroundCinematic;
    Check(out.occlusion.Present() == occludes,
          "the background occlusion exists for occlusion compositing only");
}

render::RenderView MakeView(const Case& entry) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::Pi<double> / 6.0;
    desc.nearPlane = NearPlane;
    desc.renderSize = ViewSize;
    desc.bufferSize = ViewSize;
    desc.post.cameraFstop = Fstop;
    desc.post.propagateAlpha = entry.alpha;
    render::PostDepthOfFieldSettings& lens = desc.post.depthOfField;
    lens.focalDistance = FocusDistance;
    lens.squeezeFactor = entry.squeeze;
    lens.bladeCount = entry.bladeCount;
    // f-stop이 최소 f-stop 이하면 원이고, 최소가 0이면 곧은 날이다.
    lens.minFstop = entry.shape == 0 ? Fstop : entry.shape == 1 ? 0.0f : Fstop * 0.5f;
    if (entry.effects != nullptr) {
        entry.effects(lens);
    }

    render::ViewDepthOfFieldSettings& settings = desc.depthOfFieldSettings;
    settings.gatherAccumulatorQuality = entry.accumulatorQuality;
    settings.gatherRingCount = entry.ringCount;
    settings.gatherPostfilterMethod = entry.postfilter;
    settings.scatterBackgroundCompositing = entry.backgroundCompositing;
    settings.maxForegroundRadius = MaxRadius;
    settings.maxBackgroundRadius = MaxRadius;
    render::RenderView view;
    auto made = render::MakeRenderView(desc);
    Check(made.IsOk(), "the depth of field gather test view is valid");
    if (made) {
        view = made.Value();
    }

    if (entry.upsampled) {
        view.outputSize = UpsampledOutput;
        view.temporalAA = true;
        view.temporalUpsampling = true;
    }

    return view;
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    const render::RenderView view = MakeView(entry);
    const render::DepthOfFieldPlan plan =
        render::PlanDepthOfField(view, render::MakeDepthOfFieldCocModel(view));
    const render::DepthOfFieldBokehModel bokeh =
        render::MakeDepthOfFieldBokehModel(view.post.depthOfField, view.post.cameraFstop);
    const bool planned = plan.enabled && plan.gatherForeground && plan.gatherHoleFilling &&
                         plan.gatherSlightOutOfFocus && plan.gatherBackground &&
                         plan.foregroundKind == entry.foreground &&
                         plan.backgroundKind == entry.background &&
                         plan.petzval.Active() == (entry.effects != nullptr) &&
                         static_cast<int32>(bokeh.shape) == entry.shape &&
                         (plan.preprocessSize == plan.gatherSize) != entry.upsampled;
    Check(planned, "the plan gathers every layer with the kernels of the case");
    Outputs out(allocator);
    if (!planned || !BuildInput(plan, entry.plainColor, out)) {
        Check(false, "the depth of field gather case is ready");
        return;
    }

    Context context{device, allocator, set, opened, plan, bokeh, out};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    CheckLuts(out, plan, bokeh);
    if (entry.plainColor) {
        CheckPlainLayers(out, plan);
    } else {
        CheckLayers(entry, out, plan, bokeh);
    }

    const uint32 filteredLayers[] = {0, 3};
    for (const uint32 index : filteredLayers) {
        const LayerImages& images = out.layers[index];
        const bool foreground = index == 0;
        const Image& tile = foreground ? out.tileForeground : out.tileBackground;
        ComparePostfilter(images.color, images.filteredColor, tile, foreground, plan.postfilter);
        ComparePostfilter(images.alpha, images.filteredAlpha, tile, foreground, plan.postfilter);
    }
}

} // namespace

uint32 RunDepthOfFieldGatherChecks(const char* name, graphics::Device& device,
                                   Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::DepthOfFieldShaders opened;
    Check(render::OpenDepthOfField(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the depth of field shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the depth of field gather test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the depth of field gather test leaves no validation errors");
    printf("  [%s] %s depth of field gather\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
