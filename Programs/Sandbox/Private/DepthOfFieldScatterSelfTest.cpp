#include "DepthOfFieldScatterSelfTest.h"

#include "DepthOfFieldScatterReference.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGather.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/PostDepthOfFieldScatter.h>
#include <Renderer/RenderView.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using dof_test::ScatterPixel;
using dof_test::ScatterPoint;
using dof_test::ScatterSource;
using post_test::Image;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s depth of field scatter (%s): %s\n", backendName, caseName, what);
    }
}

// view 크기다. gather는 93 × 61이라 gather 입력 밉 0(16의 배수)이 더 크다.
constexpr IntVec2 ViewSize(186, 122);
constexpr IntVec2 UpsampledOutput(279, 183);
constexpr float NearPlane = 10.0f;
constexpr float FocusDistance = 200.0f;
constexpr float Fstop = 0.025f;
// 흐림 반경 상한(화면 폭 비율)이다. 장면의 CoC는 모두 이보다 작다.
constexpr float MaxRadius = 0.2f;
// 밝은 점은 이 간격(입력 픽셀)의 칸마다 하나다.
constexpr int32 SpotCell = 6;
constexpr uint32 LayerCount = 2;
// 문턱에 아주 가까워 장치마다 갈릴 수 있는 픽셀의 한도다.
constexpr uint32 AmbiguousMismatchLimit = 4;

// f/0.1의 조리개 반경은 약 23 cm다. 통은 화면 바깥쪽 점의 흐림을 깎는다.
constexpr float VignetteFstop = 0.1f;

void RadialPetzval(render::PostDepthOfFieldSettings& lens) noexcept {
    lens.petzvalBokeh = 2.0f;
    lens.petzvalExclusionBoxExtents[0] = 0.2f;
    lens.petzvalExclusionBoxExtents[1] = 0.1f;
    lens.petzvalExclusionBoxRadius = 0.5f;
}

void TangentialPetzval(render::PostDepthOfFieldSettings& lens) noexcept {
    lens.petzvalBokeh = -3.0f;
    lens.petzvalBokehFalloff = 2.0f;
}

void LongBarrel(render::PostDepthOfFieldSettings& lens) noexcept {
    lens.barrelLength = 120.0f;
}

// 왼쪽 판과 조금 비스듬한 위쪽 판이 안으로 기운다. 길이 0인 판은 없는 것이다.
void MatteBox(render::PostDepthOfFieldSettings& lens) noexcept {
    lens.barrelLength = 5.0f;
    lens.barrelRadius = 26.0f;
    lens.matteBoxFlags[0] = render::PostMatteBoxFlag{-20.0f, 0.0f, 30.0f};
    lens.matteBoxFlags[1] = render::PostMatteBoxFlag{-15.0f, 100.0f, 40.0f};
    lens.matteBoxFlags[2] = render::PostMatteBoxFlag{-45.0f, 180.0f, 0.0f};
}

void MatteBoxAndPetzval(render::PostDepthOfFieldSettings& lens) noexcept {
    MatteBox(lens);
    RadialPetzval(lens);
}

struct Case {
    const char* label;
    // 0이면 원, 1이면 곧은 날, 2면 둥근 날이다.
    int32 shape;
    int32 bladeCount;
    float squeeze;
    bool scatterBokeh;
    bool alpha;
    bool upsampled;
    int32 accumulatorQuality;
    int32 foregroundCompositing;
    int32 backgroundCompositing;
    // 0보다 작으면 노출 텍스처가 없다.
    float exposure;
    float preExposure;
    float maxSpriteRatio;
    float distinctionLimit;
    // 렌즈 효과를 더한다(null이면 없다).
    void (*effects)(render::PostDepthOfFieldSettings& lens) noexcept = nullptr;
    float fstop = Fstop;
};

constexpr Case Cases[] = {
    {"circle, occluded background", 0, 5, 1.0f, true, false, false, 1, 1, 2, -1.0f, 1.0f, 0.5f,
     0.0f},
    {"straight blades, squeezed", 1, 5, 1.5f, true, false, false, 1, 1, 1, -1.0f, 1.0f, 0.5f, 0.0f},
    {"rounded blades, alpha, occluded background", 2, 7, 1.0f, true, true, false, 2, 1, 2, -1.0f,
     1.0f, 0.5f, 0.0f},
    {"stretched circle, alpha, upsampled input, exposed", 0, 5, 0.75f, true, true, true, 0, 1, 1,
     2.0f, 0.5f, 0.5f, 0.0f},
    {"straight blades, upsampled input, occluded background", 1, 5, 1.0f, true, false, true, 1, 1,
     2, 0.5f, 1.0f, 0.5f, 0.0f},
    {"foreground only, blades drawn as circles", 1, 5, 1.0f, false, false, false, 1, 1, 0, -1.0f,
     1.0f, 0.5f, 0.0f},
    {"background only, dropped bright spots", 0, 5, 1.0f, true, false, false, 1, 0, 1, -1.0f, 2.0f,
     0.5f, 300.0f},
    {"circle, radial petzval", 0, 5, 1.0f, true, false, false, 1, 1, 1, -1.0f, 1.0f, 0.5f, 0.0f,
     &RadialPetzval},
    {"straight blades, squeezed, occluded background, tangential petzval", 1, 5, 1.5f, true, false,
     false, 1, 1, 2, -1.0f, 1.0f, 0.5f, 0.0f, &TangentialPetzval},
    {"rounded blades, long barrel", 2, 5, 1.0f, true, false, false, 1, 1, 1, -1.0f, 1.0f, 0.5f,
     0.0f, &LongBarrel, VignetteFstop},
    {"circle, alpha, matte box", 0, 5, 1.0f, true, true, false, 2, 1, 1, -1.0f, 1.0f, 0.5f, 0.0f,
     &MatteBox, VignetteFstop},
    {"stretched blades, upsampled input, matte box and petzval", 1, 7, 0.75f, true, false, true, 1,
     1, 1, -1.0f, 1.0f, 0.5f, 0.0f, &MatteBoxAndPetzval, VignetteFstop},
    {"low quality ignores the lens effects", 0, 5, 1.0f, true, false, false, 0, 1, 1, -1.0f, 1.0f,
     0.5f, 0.0f, &MatteBoxAndPetzval, VignetteFstop},
    {"too many bright spots", 1, 5, 1.0f, true, false, false, 1, 1, 1, -1.0f, 1.0f, 1.0e-6f, 0.0f}};

struct Outputs {
    explicit Outputs(Allocator& allocator) noexcept
        : inputColor(allocator), inputCoc(allocator), exposure(allocator), neighbors(allocator),
          reducedColor(allocator), reducedCoc(allocator), edgeFactor(allocator),
          before{Image(allocator), Image(allocator)}, after{Image(allocator), Image(allocator)},
          occlusion(allocator) {
    }

    Image inputColor;
    Image inputCoc;
    Image exposure;
    Image neighbors;
    Image reducedColor;
    Image reducedCoc;
    Image edgeFactor;
    // 흩뿌리기 앞뒤의 층 색이다(전경, 배경).
    Image before[LayerCount];
    Image after[LayerCount];
    Image occlusion;
};

// 입력 픽셀의 CoC다. 위치는 gather 픽셀(93 × 61) 기준이다: 왼쪽은 배경, 오른쪽은 전경이고 오른쪽
// 아래 구석은 초점이 맞았다. 반경 3.625는 흩뿌리기를 다 켜지 않는다.
float SceneCoc(float x, float y) noexcept {
    if (x < 46.0f) {
        if (y >= 30.0f) {
            return 8.0f;
        }

        return x < 30.0f ? 5.0f : 3.625f;
    }

    if (x >= 80.0f && y >= 45.0f) {
        return 0.0f;
    }

    return y < 30.0f ? -8.0f : -5.5f;
}

// 밝은 점의 색이다. half로 줄여도 값이 그대로다.
constexpr float SpotColors[4][3] = {
    {24.0f, 12.0f, 6.0f}, {1.25f, 0.0f, 0.0f}, {2.0f, 40.0f, 1.0f}, {3.5f, 0.25f, 8.0f}};
constexpr float DimColor[4] = {0.0625f, 0.03125f, 0.046875f, 0.25f};

// 밝은 점이면 그 색 번호, 아니면 −1이다. 칸마다 자리가 달라 2 × 2 묶음의 모든 자리에 온다.
int32 SpotAt(int32 x, int32 y) noexcept {
    const int32 column = x / SpotCell;
    const int32 row = y / SpotCell;
    const int32 spotX = (row * 5 + column) % (SpotCell - 1);
    const int32 spotY = (column * 7 + row * 2) % SpotCell;
    // 몇 칸은 옆 픽셀도 밝다.
    const bool wide = (column * 3 + row) % 5 == 0;
    const int32 distance = x % SpotCell - spotX;
    const bool lit = y % SpotCell == spotY && (distance == 0 || (wide && distance == 1));
    return lit ? (column + row * 3) % 4 : -1;
}

bool BuildInput(const Case& entry, const render::DepthOfFieldPlan& plan, Outputs& out) noexcept {
    const IntVec2 size = plan.preprocessSize;
    if (!out.inputColor.Resize(size, true) || (plan.alpha && !out.inputCoc.Resize(size, false)) ||
        !out.exposure.Resize(IntVec2(1, 1), true)) {
        return false;
    }

    out.exposure.Set(0, 0, 0, entry.exposure);
    const float scaling = plan.EncodedToGather();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const int32 spot = SpotAt(x, y);
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.inputColor.Set(x, y, channel,
                                   spot >= 0 && channel < 3 ? SpotColors[spot][channel]
                                                            : DimColor[channel]);
            }

            const float encoded = SceneCoc((static_cast<float>(x) + 0.5f) * scaling,
                                           (static_cast<float>(y) + 0.5f) * scaling) /
                                  scaling;
            // half로 줄여도 값이 그대로이게 1/64 단위로 맞춘다.
            const float coc = platform::PlatformMath::Floor(encoded * 64.0f) / 64.0f;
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
    const render::ViewDepthOfFieldSettings& settings;
    const render::DepthOfFieldBokehModel& bokeh;
    const Case& entry;
    Outputs& out;
};

void CheckRejectedSelection(const Context& context, render::RenderGraph& graph,
                            render::PipelineCache& cache,
                            const render::DepthOfFieldScatterSelectInputs& inputs) noexcept {
    render::DepthOfFieldPlan nothing = context.plan;
    nothing.scatterForeground = false;
    nothing.scatterBackground = false;
    render::DepthOfFieldPlan otherAlpha = context.plan;
    otherAlpha.alpha = !otherAlpha.alpha;
    render::DepthOfFieldScatterSelectInputs bad[5] = {inputs, inputs, inputs, inputs, inputs};
    bad[0].plan = &nothing;
    bad[1].plan = &otherAlpha;
    bad[2].neighbors = render::DepthOfFieldTexture{};
    bad[3].preExposure = 0.0f;
    bad[4].bokeh = nullptr;
    bool rejected = true;
    for (const render::DepthOfFieldScatterSelectInputs& entry : bad) {
        auto added = render::AddDepthOfFieldScatterSelectPasses(graph, context.device, cache,
                                                                context.set, context.opened, entry);
        rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    }

    Check(rejected, "incomplete scatter select inputs are rejected with InvalidArgument");
}

void CheckRejectedScatter(const Context& context, render::RenderGraph& graph,
                          render::PipelineCache& cache,
                          const render::DepthOfFieldScatterInputs& inputs) noexcept {
    render::DepthOfFieldPlan nothing = context.plan;
    nothing.scatterForeground = false;
    nothing.scatterBackground = false;
    render::DepthOfFieldScatterInputs bad[4] = {inputs, inputs, inputs, inputs};
    bad[0].plan = &nothing;
    bad[1].list = render::DepthOfFieldScatterList{};
    bad[2].layers = render::DepthOfFieldGatherLayers{};
    bad[3].bokeh = nullptr;
    bool rejected = true;
    for (const render::DepthOfFieldScatterInputs& entry : bad) {
        auto added =
            render::AddDepthOfFieldScatterPasses(graph, cache, context.set, context.opened, entry);
        rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    }

    Check(rejected, "incomplete scatter inputs are rejected with InvalidArgument");
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const render::DepthOfFieldPlan& plan = context.plan;
    Outputs& out = context.out;
    render::DepthOfFieldScatterSelectInputs select;
    select.plan = &plan;
    select.settings = &context.settings;
    select.bokeh = &context.bokeh;
    select.preExposure = context.entry.preExposure;
    if (!post_test::Upload(graph, context.allocator, out.inputColor, "DepthOfFieldTestInput",
                           select.preprocess.color) ||
        (plan.alpha && !post_test::Upload(graph, context.allocator, out.inputCoc,
                                          "DepthOfFieldTestInputCoc", select.preprocess.coc)) ||
        (context.entry.exposure >= 0.0f &&
         !post_test::Upload(graph, context.allocator, out.exposure, "DepthOfFieldTestExposure",
                            select.exposure))) {
        return false;
    }

    auto tiles = render::AddDepthOfFieldTilePasses(graph, cache, context.set, context.opened, plan,
                                                   select.preprocess);
    auto neighbors = render::AddDepthOfFieldDownsamplePass(graph, cache, context.set,
                                                           context.opened, plan, select.preprocess);
    auto luts = render::AddDepthOfFieldBokehLutPasses(graph, cache, context.set, context.opened,
                                                      plan, context.bokeh);
    if (!tiles || !neighbors || !luts) {
        return false;
    }

    select.neighbors = neighbors.Value();
    CheckRejectedSelection(context, graph, cache, select);
    auto selected = render::AddDepthOfFieldScatterSelectPasses(graph, context.device, cache,
                                                               context.set, context.opened, select);
    if (!selected) {
        return false;
    }

    // 같은 입력으로 두 번 모아 하나에만 흩뿌린다.
    render::DepthOfFieldGatherInputs gather;
    gather.plan = &plan;
    gather.bokeh = &context.bokeh;
    gather.reduced = selected.Value().reduced;
    gather.tiles = tiles.Value().dilated;
    gather.luts = luts.Value();
    auto before =
        render::AddDepthOfFieldGatherPasses(graph, cache, context.set, context.opened, gather);
    auto after =
        render::AddDepthOfFieldGatherPasses(graph, cache, context.set, context.opened, gather);
    if (!before || !after) {
        return false;
    }

    render::DepthOfFieldScatterInputs scatter;
    scatter.plan = &plan;
    scatter.bokeh = &context.bokeh;
    scatter.luts = luts.Value();
    scatter.list = selected.Value().list;
    scatter.layers = after.Value();
    CheckRejectedScatter(context, graph, cache, scatter);
    if (!render::AddDepthOfFieldScatterPasses(graph, cache, context.set, context.opened, scatter)) {
        return false;
    }

    constexpr int32 LutSide = static_cast<int32>(render::DepthOfFieldBokehLutSize);
    const IntVec2 neighborSize((plan.preprocessSize.x + 1) / 2, (plan.preprocessSize.y + 1) / 2);
    bool added = captures.Add(neighbors.Value().color, out.neighbors, neighborSize, true);
    added &= captures.Add(gather.reduced.color, out.reducedColor, plan.ReducedSize(), true);
    added &= captures.Add(gather.reduced.coc, out.reducedCoc, plan.ReducedSize(), false);
    added &= captures.Add(luts.Value().edgeFactor, out.edgeFactor, IntVec2(LutSide, LutSide), true);
    added &= captures.Add(before.Value().foreground.color, out.before[0], plan.gatherSize, true);
    added &= captures.Add(before.Value().background.color, out.before[1], plan.gatherSize, true);
    added &= captures.Add(after.Value().foreground.color, out.after[0], plan.gatherSize, true);
    added &= captures.Add(after.Value().background.color, out.after[1], plan.gatherSize, true);
    added &= captures.Add(after.Value().backgroundOcclusion, out.occlusion, plan.gatherSize, true);
    return added;
}

// 고르기가 남긴 gather 입력의 대조 결과다. 층은 전경, 배경 순서다.
struct SelectStatistics {
    // 입력에서 빠진 빛의 합이다.
    double removed[LayerCount][3] = {};
    uint32 groups[LayerCount] = {};
    // 몫이 0과 1 사이인 픽셀 수다.
    uint32 partial = 0;
};

// 목록에 들지 못한 묶음은 입력 색이 그대로 남는다(dropsGroups일 때만 허용한다).
SelectStatistics CheckSelection(const Outputs& out, const ScatterSource& source,
                                bool dropsGroups) noexcept {
    SelectStatistics statistics;
    const render::DepthOfFieldPlan& plan = *source.plan;
    const IntVec2 size = plan.ReducedSize();
    const IntVec2 last(plan.preprocessSize.x - 1, plan.preprocessSize.y - 1);
    uint32 mismatches = 0;
    uint32 ambiguousMismatches = 0;
    for (int32 groupY = 0; groupY < size.y; groupY += 2) {
        for (int32 groupX = 0; groupX < size.x; groupX += 2) {
            // 묶음에서 층마다 참조처럼 빠진 픽셀과 그대로 남은 픽셀 수다.
            uint32 reducedPixels[LayerCount] = {};
            uint32 keptPixels[LayerCount] = {};
            for (int32 index = 0; index < 4; ++index) {
                const IntVec2 at(groupX + index % 2, groupY + index / 2);
                const ScatterPixel expected = dof_test::ScatterSelectReference(source, at);
                const uint32 layer = expected.coc < 0.0 ? 0 : 1;
                const IntVec2 from(math::Min(at.x, last.x), math::Min(at.y, last.y));
                bool matches = true;
                bool kept = true;
                const auto close = [](double actual, double wanted) noexcept {
                    return math::Abs(actual - wanted) <= 4.0e-3 * (1.0 + math::Abs(wanted));
                };
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double actual = out.reducedColor.At(at.x, at.y, channel);
                    const double input = out.inputColor.At(from.x, from.y, channel);
                    matches &= close(actual, expected.color[channel]);
                    kept &= close(actual, input);
                    if (expected.factor > 0.0) {
                        statistics.removed[layer][channel] += input - actual;
                    }
                }

                const double coc = plan.alpha ? out.reducedCoc.At(at.x, at.y, 0)
                                              : out.reducedColor.At(at.x, at.y, 3);
                bool rest = close(coc, expected.coc);
                if (plan.alpha) {
                    rest &= close(out.reducedColor.At(at.x, at.y, 3), expected.color[3]);
                }

                statistics.partial += expected.factor > 0.05 && expected.factor < 0.95 ? 1u : 0u;
                if (expected.factor > 0.05) {
                    reducedPixels[layer] += matches ? 1u : 0u;
                    keptPixels[layer] += kept ? 1u : 0u;
                }

                if (rest && (matches || (dropsGroups && kept))) {
                    continue;
                }

                if (expected.ambiguous) {
                    ++ambiguousMismatches;
                } else if (++mismatches <= 4) {
                    printf(
                        "    %s selection (%d, %d) factor %.4f: GPU (%.5g, %.5g, %.5g) CoC %.5g, "
                        "CPU (%.5g, %.5g, %.5g) CoC %.5g\n",
                        caseName, at.x, at.y, expected.factor,
                        double{out.reducedColor.At(at.x, at.y, 0)},
                        double{out.reducedColor.At(at.x, at.y, 1)},
                        double{out.reducedColor.At(at.x, at.y, 2)}, coc, expected.color[0],
                        expected.color[1], expected.color[2], expected.coc);
                }
            }

            for (uint32 layer = 0; layer < LayerCount; ++layer) {
                statistics.groups[layer] += reducedPixels[layer] > 0 ? 1u : 0u;
                // 묶음은 통째로 들거나 통째로 빠진다.
                mismatches += reducedPixels[layer] > 0 && keptPixels[layer] > 0 ? 1u : 0u;
            }
        }
    }

    Check(mismatches == 0, "the gather input equals the reference without the scattered light");
    Check(ambiguousMismatches <= AmbiguousMismatchLimit,
          "few pixels at the scatter thresholds differ from the reference");
    return statistics;
}

// 층 하나에 더한 빛을 점마다 합한 참조와 견준다. 알파는 그대로다.
void CompareLayer(const Outputs& out, const ScatterSource& source,
                  const Array<ScatterPoint>& points, uint32 layer) noexcept {
    const IntVec2 size = source.plan->gatherSize;
    const bool shaped = source.plan->scatterBokeh && out.edgeFactor.Present();
    const Image* edgeFactor = shaped ? &out.edgeFactor : nullptr;
    const Image* occlusion = layer == 1 && out.occlusion.Present() ? &out.occlusion : nullptr;
    // LUT 표본은 하드웨어 bilinear라 소수점 자릿수(8 bit)만큼 더 어긋난다.
    const double tolerance = shaped ? 1.0e-2 : 4.0e-3;
    uint32 mismatches = 0;
    uint32 lit = 0;
    bool alphaKept = true;
    // 렌즈 효과를 건 빛과 걸지 않은 빛의 합이다.
    render::DepthOfFieldPlan plainPlan = *source.plan;
    plainPlan.scatterLens = false;
    ScatterSource plainSource = source;
    plainSource.plan = &plainPlan;
    double lensLight = 0.0;
    double plainLight = 0.0;
    // 도형에서 직접 잰 모양과 뒤집은 모양이 각각 얼마나 다른가다.
    double turnedError[2] = {};
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            double light[3] = {};
            double shape[2] = {};
            for (const ScatterPoint& point : points) {
                const double reach =
                    point.radius * 2.0 / math::Min(source.bokeh->squeeze, 1.0f) + 2.0;
                if (point.foreground != (layer == 0) || math::Abs(x + 0.5 - point.x) > reach ||
                    math::Abs(y + 0.5 - point.y) > reach) {
                    continue;
                }

                const IntVec2 pixel(x, y);
                const double covered =
                    dof_test::ScatterCoverage(source, point, pixel, edgeFactor, occlusion);
                for (uint32 channel = 0; channel < 3; ++channel) {
                    light[channel] += point.light[channel] * covered;
                }

                if (source.plan->scatterLens) {
                    lensLight += covered;
                    plainLight +=
                        dof_test::ScatterCoverage(plainSource, point, pixel, edgeFactor, occlusion);
                } else if (shaped && occlusion == nullptr) {
                    shape[0] += point.light[1] *
                                dof_test::ScatterShapeCoverage(source, point, pixel, false);
                    shape[1] +=
                        point.light[1] * dof_test::ScatterShapeCoverage(source, point, pixel, true);
                }
            }

            alphaKept &= out.after[layer].At(x, y, 3) == out.before[layer].At(x, y, 3);
            lit += light[0] + light[1] + light[2] > 0.01 ? 1u : 0u;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double before = out.before[layer].At(x, y, channel);
                const double actual = out.after[layer].At(x, y, channel);
                const double wanted = before + light[channel];
                if (!(math::Abs(actual - wanted) <= tolerance * (1.0 + wanted)) &&
                    ++mismatches <= 4) {
                    printf("    %s layer %u (%d, %d) channel %u: GPU %.6g CPU %.6g before %.6g\n",
                           caseName, layer, x, y, channel, actual, wanted, before);
                }
            }

            const double added =
                double{out.after[layer].At(x, y, 1)} - out.before[layer].At(x, y, 1);
            turnedError[0] += math::Abs(added - shape[0]);
            turnedError[1] += math::Abs(added - shape[1]);
        }
    }

    Check(mismatches == 0, layer == 0 ? "the foreground gains the light of the scattered points"
                                      : "the background gains the light of the scattered points");
    Check(alphaKept, "scattering keeps the layer alpha");
    Check(lit > 0, "the scattered points light some pixels of the layer");
    if (source.plan->scatterLens) {
        Check(lensLight > 0.1 * plainLight && lensLight < 0.97 * plainLight,
              "the lens effects cut a part of the bokeh");
    } else if (shaped && occlusion == nullptr && source.bokeh->bladeCount % 2 == 1) {
        // 전경은 조리개가 뒤집혀 맺히고 배경은 바로 맺힌다.
        const double right = turnedError[layer == 0 ? 1 : 0];
        const double wrong = turnedError[layer == 0 ? 0 : 1];
        Check(right < 0.5 * wrong, "the blades point the way the lens turns the layer");
    }
}

// 가려지지 않는 층은 입력에서 빠진 빛을 그대로 받는다(gather 픽셀 넓이로 환산한다).
void CheckEnergy(const Outputs& out, const render::DepthOfFieldPlan& plan,
                 const SelectStatistics& selected, uint32 layer) noexcept {
    const double scaling = plan.EncodedToGather();
    bool kept = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        double added = 0.0;
        for (int32 y = 0; y < plan.gatherSize.y; ++y) {
            for (int32 x = 0; x < plan.gatherSize.x; ++x) {
                added += double{out.after[layer].At(x, y, channel)} -
                         out.before[layer].At(x, y, channel);
            }
        }

        const double removed = selected.removed[layer][channel] * scaling * scaling;
        const bool close = removed > 0.0 && math::Abs(added - removed) <= 0.03 * removed;
        if (!close) {
            printf("    %s layer %u channel %u: added %.6g, removed %.6g\n", caseName, layer,
                   channel, added, removed);
        }

        kept &= close;
    }

    Check(kept, "the light added to the layer equals the light taken from the gather input");
}

render::ViewDesc MakeDesc(const Case& entry) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::Pi<double> / 6.0;
    desc.nearPlane = NearPlane;
    desc.renderSize = ViewSize;
    desc.bufferSize = ViewSize;
    desc.post.cameraFstop = entry.fstop;
    desc.post.propagateAlpha = entry.alpha;
    render::PostDepthOfFieldSettings& lens = desc.post.depthOfField;
    lens.focalDistance = FocusDistance;
    lens.squeezeFactor = entry.squeeze;
    lens.bladeCount = entry.bladeCount;
    // f-stop이 최소 f-stop 이하면 원이고, 최소가 0이면 곧은 날이다.
    lens.minFstop = entry.shape == 0 ? entry.fstop : entry.shape == 1 ? 0.0f : entry.fstop * 0.5f;
    if (entry.effects != nullptr) {
        entry.effects(lens);
    }

    render::ViewDepthOfFieldSettings& settings = desc.depthOfFieldSettings;
    settings.gatherAccumulatorQuality = entry.accumulatorQuality;
    settings.gatherDistinctionLimit = entry.distinctionLimit;
    settings.scatterForegroundCompositing = entry.foregroundCompositing;
    settings.scatterBackgroundCompositing = entry.backgroundCompositing;
    settings.scatterBokeh = entry.scatterBokeh;
    settings.scatterMaxSpriteRatio = entry.maxSpriteRatio;
    settings.maxForegroundRadius = MaxRadius;
    settings.maxBackgroundRadius = MaxRadius;
    return desc;
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    const render::ViewDesc desc = MakeDesc(entry);
    auto made = render::MakeRenderView(desc);
    Check(made.IsOk(), "the depth of field scatter test view is valid");
    if (!made) {
        return;
    }

    render::RenderView view = made.Value();
    if (entry.upsampled) {
        view.outputSize = UpsampledOutput;
        view.temporalAA = true;
        view.temporalUpsampling = true;
    }

    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    const render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, model);
    const render::DepthOfFieldBokehModel bokeh =
        render::MakeDepthOfFieldBokehModel(view.post.depthOfField, view.post.cameraFstop);
    const bool scatters[LayerCount] = {entry.foregroundCompositing != 0,
                                       entry.backgroundCompositing != 0};
    const bool planned =
        plan.enabled && plan.gatherForeground && plan.gatherBackground &&
        plan.scatterForeground == scatters[0] && plan.scatterBackground == scatters[1] &&
        plan.scatterLens == (entry.effects != nullptr && entry.accumulatorQuality != 0) &&
        static_cast<int32>(bokeh.shape) == entry.shape &&
        (plan.preprocessSize == plan.gatherSize) != entry.upsampled;
    Check(planned, "the plan scatters the layers of the case");
    Outputs out(allocator);
    if (!planned || !BuildInput(entry, plan, out)) {
        Check(false, "the depth of field scatter case is ready");
        return;
    }

    Context context{device, allocator, set, opened, plan, desc.depthOfFieldSettings,
                    bokeh,  entry,     out};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    const bool complete = out.neighbors.Present() && out.reducedColor.Present() &&
                          out.reducedCoc.Present() == plan.alpha && out.before[0].Present() &&
                          out.before[1].Present() && out.after[0].Present() &&
                          out.after[1].Present() &&
                          out.occlusion.Present() == (entry.backgroundCompositing == 2);
    Check(complete, "the passes make the textures of the case");
    if (!complete) {
        return;
    }

    ScatterSource source;
    source.color = &out.inputColor;
    source.coc = plan.alpha ? &out.inputCoc : nullptr;
    source.neighbors = &out.neighbors;
    source.plan = &plan;
    source.settings = &desc.depthOfFieldSettings;
    source.bokeh = &bokeh;
    source.model = &model;
    source.lens = &desc.post.depthOfField;
    source.exposure = entry.exposure >= 0.0f ? entry.exposure : 1.0;
    source.preExposure = entry.preExposure;
    const render::DepthOfFieldScatterLayout layout =
        render::MakeDepthOfFieldScatterLayout(plan, entry.maxSpriteRatio, uint64{1} << 24);
    const bool dropsGroups = math::Max(layout.foregroundGroups, layout.backgroundGroups) ==
                             render::MinDepthOfFieldScatterGroups;
    const SelectStatistics selected = CheckSelection(out, source, dropsGroups);
    Check(selected.partial > 0, "some points are scattered in part");
    Array<ScatterPoint> points(allocator);
    if (!dof_test::ScatterPoints(source, points)) {
        Check(false, "the reference point list fits in memory");
        return;
    }

    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        if (!scatters[layer]) {
            Check(selected.groups[layer] == 0, "a layer without scattering keeps its points");
            continue;
        }

        if (dropsGroups) {
            // 어느 묶음이 들지는 정해지지 않지만 수는 한도와 같다.
            Check(selected.groups[layer] == render::MinDepthOfFieldScatterGroups,
                  "a full list drops the groups past its limit");
        } else {
            Check(selected.groups[layer] > render::MinDepthOfFieldScatterGroups,
                  "the scene scatters many groups in each layer");
            CompareLayer(out, source, points, layer);
        }

        if ((layer == 0 || entry.backgroundCompositing == 1) && entry.distinctionLimit == 0.0f &&
            !plan.scatterLens) {
            CheckEnergy(out, plan, selected, layer);
        }
    }
}

} // namespace

uint32 RunDepthOfFieldScatterChecks(const char* name, graphics::Device& device,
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
    Check(device.WaitIdle().IsOk(), "the device idles after the depth of field scatter test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the depth of field scatter test leaves no validation errors");
    printf("  [%s] %s depth of field scatter\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
