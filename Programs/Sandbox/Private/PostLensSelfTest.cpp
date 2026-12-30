#include "PostLensSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostLensGpu.h>
#include <Renderer/PostUpscale.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using post_test::Image;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s post lens (%s): %s\n", backendName, caseName, what);
    }
}

constexpr IntVec2 RenderSize(160, 96);
constexpr IntVec2 RectMin(6, 4);
constexpr IntVec2 Extent(176, 104);
constexpr IntVec2 DirtSize(40, 24);
constexpr IntVec2 VignetteTextureSize(16, 8);
// 정사각형도 2의 거듭제곱도 아니라 합 pass가 한쪽 변을 먼저 1로 줄인다.
constexpr IntVec2 GrainSize(24, 70);
constexpr uint32 FrameIndex = 5;
constexpr double GrainScreenWidth = 1920.0;
// 8 bit 양자화와 half로 자른 참조 장면의 오차다.
constexpr double Tolerance = 1.6 / 255.0;
constexpr double GrainWeights[3] = {0.0405549846, 0.7329697996, -0.0315675100};

enum class GrainSource : uint8 {
    Off,
    Builtin,
    Authored
};

struct Case {
    const char* label;
    float vignetteIntensity;
    render::VignetteType vignette;
    bool tint;
    float fringe;
    bool dirt;
    GrainSource grain;
    // 거짓이면 사슬에 렌즈 텍스처를 주지 않는다.
    bool inputs;
};

constexpr Case Cases[] = {
    {"oval vignette", 0.8f, render::VignetteType::Oval, false, 0.0f, false, GrainSource::Off, true},
    {"texture vignette", 0.75f, render::VignetteType::Texture, false, 0.0f, false, GrainSource::Off,
     true},
    {"tint and fringe", 0.0f, render::VignetteType::CosineFourthLaw, true, 5.0f, false,
     GrainSource::Off, true},
    {"dirt mask", 0.0f, render::VignetteType::CosineFourthLaw, true, 0.0f, true, GrainSource::Off,
     true},
    {"built-in grain", 0.0f, render::VignetteType::CosineFourthLaw, false, 0.0f, false,
     GrainSource::Builtin, true},
    {"authored grain", 0.0f, render::VignetteType::CosineFourthLaw, false, 0.0f, false,
     GrainSource::Authored, true},
    {"all effects", 0.6f, render::VignetteType::CosineFourthLaw, true, 3.0f, true,
     GrainSource::Authored, true},
    {"no textures", 0.6f, render::VignetteType::Texture, true, 0.0f, true, GrainSource::Authored,
     false}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : scene(allocator), dirt(allocator), vignette(allocator), grain(allocator),
          builtin(allocator), bloom(allocator), result(allocator), expected(allocator),
          reference(allocator) {
    }

    Image scene;
    Image dirt;
    Image vignette;
    Image grain;
    // 내장 grain의 값이다. 올리지 않고 참조 계산에만 쓴다.
    Image builtin;
    Image bloom;
    Image result;
    // 효과를 CPU로 적용한 장면과 그것을 그린 결과다.
    Image expected;
    Image reference;
};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const render::PostLensShaders& opened;
    const Case& entry;
    const render::PostSettings& settings;
    Images& images;
    IntVec2 bloomSize;
    bool referencePass = false;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
};

// 밝기가 넓게 퍼진 장면이다. 사각형 밖은 읽으면 드러나는 값이다. 값은 모두 half로 정확하다.
bool BuildImages(Images& out) noexcept {
    if (!out.scene.Resize(Extent, true) || !out.dirt.Resize(DirtSize, true) ||
        !out.vignette.Resize(VignetteTextureSize, true) || !out.grain.Resize(GrainSize, true) ||
        !out.expected.Resize(Extent, true) ||
        !out.builtin.Resize(IntVec2(render::BuiltinFilmGrainSize, render::BuiltinFilmGrainSize),
                            true)) {
        return false;
    }

    for (int32 y = 0; y < Extent.y; ++y) {
        for (int32 x = 0; x < Extent.x; ++x) {
            const int32 localX = x - RectMin.x;
            const int32 localY = y - RectMin.y;
            const bool inside =
                localX >= 0 && localY >= 0 && localX < RenderSize.x && localY < RenderSize.y;
            const bool band = ((localX + 1024) / 12) % 2 == 0;
            const float level = static_cast<float>(1 + (localY + 1024) / 8 % 8) * 0.125f;
            const float color[4] = {band ? level : 0.0625f, 0.25f * level,
                                    band ? 0.03125f : 0.5f * level, band ? 1.0f : 0.25f};
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.scene.Set(x, y, channel, inside ? color[channel] : 50.0f);
            }
        }
    }

    for (int32 y = 0; y < DirtSize.y; ++y) {
        for (int32 x = 0; x < DirtSize.x; ++x) {
            const float spot = ((x / 5) + (y / 3)) % 3 == 0 ? 1.0f : 0.125f;
            out.dirt.Set(x, y, 0, spot);
            out.dirt.Set(x, y, 1, 0.5f * spot);
            out.dirt.Set(x, y, 2, 1.0f - 0.5f * spot);
            out.dirt.Set(x, y, 3, 1.0f);
        }
    }

    for (int32 y = 0; y < VignetteTextureSize.y; ++y) {
        for (int32 x = 0; x < VignetteTextureSize.x; ++x) {
            // 위아래와 좌우가 다르다.
            const float value = static_cast<float>(1 + y) * 0.125f - static_cast<float>(x) / 32.0f;
            out.vignette.Set(x, y, 0, value > 0.0f ? value : 0.0f);
            out.vignette.Set(x, y, 1, 9.0f);
            out.vignette.Set(x, y, 2, 9.0f);
            out.vignette.Set(x, y, 3, 9.0f);
        }
    }

    for (int32 y = 0; y < GrainSize.y; ++y) {
        for (int32 x = 0; x < GrainSize.x; ++x) {
            const int32 noise = (x * 7 + y * 13 + x * y * 5) % 16;
            out.grain.Set(x, y, 0, static_cast<float>(noise) * 0.0625f);
            out.grain.Set(x, y, 1, 0.5f + static_cast<float>(noise) * 0.03125f);
            // 합이 0인 채널은 평균을 맞추지 않는다.
            out.grain.Set(x, y, 2, 0.0f);
            out.grain.Set(x, y, 3, 1.0f);
        }
    }

    static uint8 pixels[render::BuiltinFilmGrainBytes];
    if (!render::MakeBuiltinFilmGrain(Span<uint8>(pixels, sizeof(pixels)))) {
        return false;
    }

    usize offset = 0;
    for (int32 y = 0; y < render::BuiltinFilmGrainSize; ++y) {
        for (int32 x = 0; x < render::BuiltinFilmGrainSize; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.builtin.Set(x, y, channel, static_cast<float>(pixels[offset]) / 255.0f);
                ++offset;
            }
        }
    }

    return true;
}

render::PostSettings CaseSettings(const Case& entry) noexcept {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Manual;
    settings.applyPhysicalCameraExposure = false;
    settings.quantizationDither = false;
    settings.propagateAlpha = true;
    // FXAA가 뒤에 있으면 tone map이 LDR 중간에 쓴다.
    settings.antiAliasing = render::AntiAliasingMethod::Fxaa;
    settings.bloomIntensity = entry.dirt ? 0.675f : 0.0f;
    settings.vignetteIntensity = entry.vignetteIntensity;
    render::PostLensSettings& lens = settings.lens;
    lens.vignetteType = entry.vignette;
    lens.vignetteCenter[0] = 0.625f;
    lens.vignetteCenter[1] = 0.25f;
    lens.vignetteColor[0] = 0.5f;
    lens.vignetteColor[2] = 0.125f;
    lens.vignetteSize[0] = 1.5f;
    lens.vignetteSize[1] = 0.75f;
    lens.vignetteSoftness = 2.0f;
    if (entry.tint) {
        lens.sceneColorTint[0] = 0.5f;
        lens.sceneColorTint[1] = 1.25f;
    }

    lens.fringeIntensity = entry.fringe;
    lens.fringeStartOffset = 0.25f;
    if (entry.dirt) {
        lens.bloomDirtMaskIntensity = 4.0f;
        lens.bloomDirtMaskTint[1] = 1.0f;
    }

    if (entry.grain != GrainSource::Off) {
        lens.filmGrainIntensity = 0.75f;
        lens.filmGrainIntensityShadows = 0.25f;
        lens.filmGrainIntensityMidtones = 1.0f;
        lens.filmGrainIntensityHighlights = 0.5f;
        lens.filmGrainScale[0] = 12.0f;
        lens.filmGrainScale[1] = 9.0f;
    }

    return settings;
}

render::GraphTexture CreateDisplay(render::RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(RenderSize.x);
    desc.height = static_cast<uint32>(RenderSize.y);
    desc.format = render::RendererDisplayFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, "PostLensTestDisplay");
    return texture ? texture.Value() : render::GraphTexture{};
}

bool UploadLens(render::RenderGraph& graph, Allocator& allocator, const Image& image,
                const char* name, render::PostLensTexture& out) noexcept {
    out.size = image.Size();
    return post_test::Upload(graph, allocator, image, name, out.texture);
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    Images& images = context.images;
    render::PostChainShaders& post = context.chain;
    render::PostChainInputs inputs;
    inputs.sceneColorExtent = Extent;
    inputs.viewRectMin = RectMin;
    inputs.renderSize = RenderSize;
    inputs.outputSize = RenderSize;
    inputs.settings = &context.settings;
    inputs.outputTexture = CreateDisplay(graph);
    inputs.frameIndex = FrameIndex;
    inputs.applyLocalExposureToBloom = false;
    const Image& scene = context.referencePass ? images.expected : images.scene;
    if (!post_test::Upload(graph, context.allocator, scene, "PostLensTestScene",
                           inputs.sceneColor) ||
        !render::OpenPostChain(context.allocator, context.set, cache, post)) {
        return false;
    }

    render::PostLensInputs lens;
    if (!context.referencePass && context.entry.inputs) {
        lens.shaders = &context.opened;
        lens.shaderSet = &context.set;
        if (!UploadLens(graph, context.allocator, images.dirt, "PostLensTestDirt",
                        lens.bloomDirtMask) ||
            !UploadLens(graph, context.allocator, images.vignette, "PostLensTestVignette",
                        lens.vignette) ||
            (context.entry.grain == GrainSource::Authored &&
             !UploadLens(graph, context.allocator, images.grain, "PostLensTestGrain",
                         lens.filmGrain))) {
            return false;
        }

        inputs.lens = &lens;
    }

    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    const render::PostChainOutputs& outputs = chain.Value();
    context.bloomSize = outputs.bloomSize;
    return captures.AddLdr(outputs.tonemapLdr,
                           context.referencePass ? images.reference : images.result, RenderSize) &&
           (context.referencePass ||
            captures.Add(outputs.bloom, images.bloom, outputs.bloomSize, true));
}

int32 WrapIndex(int32 index, int32 size) noexcept {
    const int32 wrapped = index % size;
    return wrapped < 0 ? wrapped + size : wrapped;
}

// u, v(UV) 자리의 bilinear 표본이다. wrap이 거짓이면 가장자리로 자른다.
double SampleImage(const Image& image, double u, double v, uint32 channel, bool wrap) noexcept {
    const IntVec2 size = image.Size();
    const double px = u * size.x - 0.5;
    const double py = v * size.y - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const auto place = [wrap](double base, int32 step, int32 extent) noexcept {
        const int32 index = static_cast<int32>(base) + step;
        return wrap ? WrapIndex(index, extent) : math::Clamp(index, 0, extent - 1);
    };
    const int32 x0 = place(bx, 0, size.x);
    const int32 x1 = place(bx, 1, size.x);
    const int32 y0 = place(by, 0, size.y);
    const int32 y1 = place(by, 1, size.y);
    const double top = math::Lerp(static_cast<double>(image.At(x0, y0, channel)),
                                  static_cast<double>(image.At(x1, y0, channel)), px - bx);
    const double bottom = math::Lerp(static_cast<double>(image.At(x0, y1, channel)),
                                     static_cast<double>(image.At(x1, y1, channel)), px - bx);
    return math::Lerp(top, bottom, py - by);
}

// 화면 좌표([−1, 1], y는 아래가 +)의 장면 색이다(view 사각형 안쪽으로 자른다).
double SampleScene(const Image& scene, double x, double y, uint32 channel) noexcept {
    const double px = math::Clamp((x * 0.5 + 0.5) * RenderSize.x - 0.5, 0.0, RenderSize.x - 1.0);
    const double py = math::Clamp((y * 0.5 + 0.5) * RenderSize.y - 0.5, 0.0, RenderSize.y - 1.0);
    const int32 x0 = static_cast<int32>(px);
    const int32 y0 = static_cast<int32>(py);
    const int32 x1 = math::Min(x0 + 1, RenderSize.x - 1);
    const int32 y1 = math::Min(y0 + 1, RenderSize.y - 1);
    const auto at = [&](int32 tx, int32 ty) noexcept {
        return static_cast<double>(scene.At(tx + RectMin.x, ty + RectMin.y, channel));
    };
    return math::Lerp(math::Lerp(at(x0, y0), at(x1, y0), px - x0),
                      math::Lerp(at(x0, y1), at(x1, y1), px - x0), py - y0);
}

double FringeOffset(double screen, double start, double scale) noexcept {
    const double distance = math::Clamp(math::Abs(screen) - start, 0.0, 1.0);
    return screen - (screen < 0.0 ? -distance : distance) * scale;
}

double SmoothStep(double low, double high, double value) noexcept {
    const double t = math::Clamp((value - low) / (high - low), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// vignette가 가장자리 색 대신 화면을 남기는 비율이다. y는 위가 +인 화면 좌표다.
double VignetteWeight(const render::PostSettings& settings, const Image& texture, double x,
                      double y) noexcept {
    const render::PostLensSettings& lens = settings.lens;
    const double intensity = settings.vignetteIntensity;
    const double width = RenderSize.x;
    const double height = RenderSize.y;
    const double centerX = lens.vignetteCenter[0] - 0.5;
    const double centerY = lens.vignetteCenter[1] - 0.5;
    if (lens.vignetteType == render::VignetteType::Texture) {
        const double u = x * math::Min(width / height, 1.0) / lens.vignetteSize[0] - centerX;
        const double v = y * math::Min(height / width, 1.0) / lens.vignetteSize[1] - centerY;
        const double mask = SampleImage(texture, u * 0.5 + 0.5, v * 0.5 + 0.5, 0, true);
        return math::Lerp(1.0, mask, intensity);
    }

    const double aspect = height / width;
    const double scale =
        platform::PlatformMath::Sqrt(2.0) / platform::PlatformMath::Sqrt(1.0 + aspect * aspect);
    const double px = x * scale;
    const double py = y * aspect * scale;
    if (lens.vignetteType == render::VignetteType::CosineFourthLaw) {
        const double qx = (px - centerX) * intensity;
        const double qy = (py - centerY) * intensity;
        const double cosine = 1.0 / (1.0 + qx * qx + qy * qy);
        return cosine * cosine;
    }

    const double qx = px / lens.vignetteSize[0] - centerX;
    const double qy = py / lens.vignetteSize[1] - centerY;
    const double inside = math::Clamp(1.0 - qx * qx - qy * qy, 0.0, 1.0);
    return math::Lerp(
        1.0, platform::PlatformMath::Pow(inside, static_cast<double>(lens.vignetteSoftness)),
        intensity);
}

// grain을 화면에 놓는 값이다.
struct GrainReference {
    const Image* image = nullptr;
    // 채널 평균의 역수다(합이 0이면 1).
    double decode[3] = {1.0, 1.0, 1.0};
    double scaleX = 0.0;
    double scaleY = 0.0;
    double offsetX = 0.0;
    double offsetY = 0.0;
};

GrainReference MakeGrain(const Context& context) noexcept {
    GrainReference grain;
    const Case& entry = context.entry;
    if (entry.grain == GrainSource::Off || !entry.inputs) {
        return grain;
    }

    const render::PostLensSettings& lens = context.settings.lens;
    grain.image =
        entry.grain == GrainSource::Builtin ? &context.images.builtin : &context.images.grain;
    const IntVec2 size = grain.image->Size();
    for (uint32 channel = 0; channel < 3; ++channel) {
        double sum = 0.0;
        for (int32 y = 0; y < size.y; ++y) {
            for (int32 x = 0; x < size.x; ++x) {
                sum += grain.image->At(x, y, channel);
            }
        }

        grain.decode[channel] = sum > 0.0 ? size.x * size.y / sum : 1.0;
    }

    grain.scaleX = GrainScreenWidth / size.x / lens.filmGrainScale[0];
    grain.scaleY = GrainScreenWidth * RenderSize.y / RenderSize.x / size.y / lens.filmGrainScale[1];
    grain.offsetX = render::PostHalton(FrameIndex + 1, 2);
    grain.offsetY = render::PostHalton(FrameIndex + 1, 3);
    return grain;
}

// 효과를 적용한 장면(노출 앞)을 images.expected에 만든다. exposure는 이 사슬의 노출 배율이다.
void ApplyEffects(const Context& context, double exposure) noexcept {
    Images& images = context.images;
    const render::PostSettings& settings = context.settings;
    const render::PostLensSettings& lens = settings.lens;
    const render::FringeScales fringe = render::ComputeFringeScales(lens);
    const GrainReference grain = MakeGrain(context);
    const bool vignette =
        settings.vignetteIntensity > 0.0f &&
        (lens.vignetteType != render::VignetteType::Texture || context.entry.inputs);
    for (int32 y = 0; y < RenderSize.y; ++y) {
        for (int32 x = 0; x < RenderSize.x; ++x) {
            const double u = (x + 0.5) / RenderSize.x;
            const double v = (y + 0.5) / RenderSize.y;
            const double sx = u * 2.0 - 1.0;
            const double sy = v * 2.0 - 1.0;
            const double weight =
                vignette ? VignetteWeight(settings, images.vignette, sx, -sy) : 1.0;
            const double scales[4] = {fringe.red, fringe.green, 0.0, fringe.red};
            double color[3];
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double fx = FringeOffset(sx, lens.fringeStartOffset, scales[channel]);
                const double fy = FringeOffset(sy, lens.fringeStartOffset, scales[channel]);
                double value =
                    SampleScene(images.scene, fx, fy, channel) * lens.sceneColorTint[channel];
                if (images.bloom.Present()) {
                    double dirt = 1.0;
                    if (context.entry.inputs) {
                        dirt += SampleImage(images.dirt, u, v, channel, false) *
                                lens.bloomDirtMaskTint[channel] * lens.bloomDirtMaskIntensity /
                                settings.bloomIntensity;
                    }

                    value += SampleImage(images.bloom, u, v, channel, false) * dirt;
                }

                color[channel] =
                    value * exposure *
                    math::Lerp(static_cast<double>(lens.vignetteColor[channel]), 1.0, weight);
            }

            if (grain.image != nullptr) {
                const double luminance = color[0] * GrainWeights[0] + color[1] * GrainWeights[1] +
                                         color[2] * GrainWeights[2];
                const double shadows = 1.0 - SmoothStep(0.0, lens.filmGrainShadowsMax, luminance);
                const double highlights =
                    SmoothStep(lens.filmGrainHighlightsMin, lens.filmGrainHighlightsMax, luminance);
                const double intensity =
                    lens.filmGrainIntensity *
                    (lens.filmGrainIntensityShadows * shadows +
                     lens.filmGrainIntensityMidtones * (1.0 - shadows - highlights) +
                     lens.filmGrainIntensityHighlights * highlights);
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double value =
                        SampleImage(*grain.image, u * grain.scaleX + grain.offsetX,
                                    v * grain.scaleY + grain.offsetY, channel, true) *
                        grain.decode[channel];
                    color[channel] =
                        math::Max(color[channel] * math::Lerp(1.0, value, intensity), 0.0);
                }
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                images.expected.Set(x + RectMin.x, y + RectMin.y, channel,
                                    static_cast<float>(color[channel] / exposure));
            }

            images.expected.Set(
                x + RectMin.x, y + RectMin.y, 3,
                static_cast<float>(
                    SampleScene(images.scene, FringeOffset(sx, lens.fringeStartOffset, scales[3]),
                                FringeOffset(sy, lens.fringeStartOffset, scales[3]), 3)));
        }
    }
}

void Compare(const Images& images) noexcept {
    uint32 different = 0;
    double worst = 0.0;
    IntVec2 where(0, 0);
    for (int32 y = 0; y < RenderSize.y; ++y) {
        for (int32 x = 0; x < RenderSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                const double error =
                    math::Abs(static_cast<double>(images.result.At(x, y, channel)) -
                              static_cast<double>(images.reference.At(x, y, channel)));
                different += error > Tolerance ? 1u : 0u;
                if (error > worst) {
                    worst = error;
                    where = IntVec2(x, y);
                }
            }
        }
    }

    if (different != 0) {
        printf("    %u values differ, worst %.4f at (%d, %d): %.4f %.4f %.4f %.4f, expected %.4f "
               "%.4f %.4f %.4f\n",
               different, worst, where.x, where.y, images.result.At(where.x, where.y, 0),
               images.result.At(where.x, where.y, 1), images.result.At(where.x, where.y, 2),
               images.result.At(where.x, where.y, 3), images.reference.At(where.x, where.y, 0),
               images.reference.At(where.x, where.y, 1), images.reference.At(where.x, where.y, 2),
               images.reference.At(where.x, where.y, 3));
    }

    Check(different == 0, "the tone map matches the effects applied on the CPU");
}

// 효과가 실제로 화면을 바꾸는지 본다(둘 다 꺼진 채 같은 것이 아니게).
uint32 ChangedPixels(const Images& images) noexcept {
    uint32 changed = 0;
    for (int32 y = 0; y < RenderSize.y; ++y) {
        for (int32 x = 0; x < RenderSize.x; ++x) {
            bool differs = false;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float before = images.scene.At(x + RectMin.x, y + RectMin.y, channel);
                const float after = images.expected.At(x + RectMin.x, y + RectMin.y, channel);
                differs = differs || math::Abs(before - after) > 0.01f;
            }

            changed += differs ? 1u : 0u;
        }
    }

    return changed;
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::PostLensShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    if (!BuildImages(images)) {
        Check(false, "the case fits in memory");
        return;
    }

    const render::PostSettings settings = CaseSettings(entry);
    Context context{allocator, set, opened, entry, settings, images, IntVec2(0, 0)};
    {
        post_test::Captures captures;
        if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
            return;
        }
    }

    Check(images.bloom.Present() == entry.dirt, "bloom is drawn only when it is on");
    const double exposure = render::FixedExposureScale(
        render::ComputeEyeAdaptationParameters(settings, render::EyeAdaptationOptions{}));
    ApplyEffects(context, exposure);
    Check(ChangedPixels(images) > static_cast<uint32>(RenderSize.x * RenderSize.y) / 8,
          "the effects change the picture");
    render::PostSettings plain;
    plain.exposureMethod = settings.exposureMethod;
    plain.applyPhysicalCameraExposure = false;
    plain.quantizationDither = false;
    plain.propagateAlpha = true;
    plain.antiAliasing = settings.antiAliasing;
    plain.bloomIntensity = 0.0f;
    plain.vignetteIntensity = 0.0f;
    Context reference{allocator, set, opened, entry, plain, images, IntVec2(0, 0), true};
    post_test::Captures captures;
    if (post_test::RunGraph(device, allocator, &AddPasses, &reference, captures, &Check)) {
        Compare(images);
    }
}

} // namespace

uint32 RunPostLensChecks(const char* name, graphics::Device& device,
                         Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::PostLensShaders opened;
    Check(render::OpenPostLens(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the lens shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the post lens test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the post lens test leaves no validation errors");
    printf("  [%s] %s post lens\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
