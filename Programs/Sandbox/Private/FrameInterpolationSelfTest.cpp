#include "FrameInterpolationSelfTest.h"

#include "FrameGenerationTestPattern.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include "TexelCodec.h"
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <Renderer/FrameInterpolation.h>
#include <Shared/VelocityLayout.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using frame_generation_test::LatticeValue;
using frame_generation_test::Pattern;
using platform::PlatformMath;
using post_test::Image;

uint32 interpolationFailures = 0;
const char* interpolationBackend = "";

void InterpolationCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++interpolationFailures;
        printf("  [FAIL] %s: frame interpolation: %s\n", interpolationBackend, what);
    }
}

constexpr IntVec2 WindowSize(640, 360);
// 보간한 그림과 정답의 차이가 이 안이면 같은 그림이다.
constexpr float SameColor = 1.0f / 255.0f;
constexpr uint32 ColorChannels = 3;
// 이력을 비운 뒤 이만큼 생성하기 전에는 optical flow를 섞지 않는다(FFX1 원문).
constexpr uint32 FlowBlendFrame = 10;
// near 평면(cm)과 장치 깊이다. 역 깊이라 큰 값이 가깝다: 배경은 10 m, 물체는 20 cm다.
constexpr float NearPlane = 10.0f;
constexpr float BackgroundDepth = 0.01f;
constexpr float ObjectDepth = 0.5f;
// 장면 사각형 밖의 색이다.
constexpr float BorderColor[ColorChannels] = {0.7f, 0.2f, 0.1f};
// 시각의 단위는 프레임의 절반이다. 그린 프레임은 짝수, 생성 프레임은 홀수 시각이다.
constexpr int32 TicksPerFrame = 2;

// 움직이는 장면이다. 색은 자리와 시각의 함수라 어느 시각이든 정답을 직접 그린다.
struct Scene {
    // null이면 채도가 높은 블록 무늬다. 앞뒤 색이 크게 달라 optical flow를 고른다.
    const Pattern* background = nullptr;
    const Pattern* object = nullptr;
    // 시각마다의 이동(창 픽셀)이다.
    IntVec2 backgroundStep;
    IntVec2 objectStep;
    // 시각 0의 물체 사각형이다. object가 null이면 물체가 없다.
    IntVec2 objectMin;
    IntVec2 objectSize;
    // 0보다 크면 물체는 이 간격마다 끝의 objectGap만큼 뚫린 창살이다.
    int32 objectPeriod = 0;
    int32 objectGap = 0;
    // 채널마다 곱하는 값이다. 1보다 밝은 색과 음수 색(sRGB 밖의 색)을 만든다.
    float scale[ColorChannels] = {1.0f, 1.0f, 1.0f};
};

struct Texel {
    float color[ColorChannels] = {};
    // 시각마다의 이동과 장치 깊이다.
    IntVec2 step;
    float depth = BackgroundDepth;
};

constexpr IntVec2 PatternOrigin(256, 128);

Texel SampleScene(const Scene& scene, IntVec2 position, int32 tick) noexcept {
    Texel texel;
    if (scene.object != nullptr) {
        const IntVec2 local(position.x - scene.objectMin.x - scene.objectStep.x * tick,
                            position.y - scene.objectMin.y - scene.objectStep.y * tick);
        const bool inside = local.x >= 0 && local.y >= 0 && local.x < scene.objectSize.x &&
                            local.y < scene.objectSize.y;
        const bool gap = inside && scene.objectPeriod > 0 &&
                         local.x % scene.objectPeriod >= scene.objectPeriod - scene.objectGap;
        if (inside && !gap) {
            const float value = scene.object->At(local.x, local.y);
            for (uint32 channel = 0; channel < ColorChannels; ++channel) {
                texel.color[channel] = scene.scale[channel] * value;
            }

            texel.step = scene.objectStep;
            texel.depth = ObjectDepth;
            return texel;
        }
    }

    texel.step = scene.backgroundStep;
    const IntVec2 source(position.x - scene.backgroundStep.x * tick + PatternOrigin.x,
                         position.y - scene.backgroundStep.y * tick + PatternOrigin.y);
    if (scene.background != nullptr) {
        const float value = scene.background->At(source.x, source.y);
        for (uint32 channel = 0; channel < ColorChannels; ++channel) {
            texel.color[channel] = scene.scale[channel] * value;
        }

        return texel;
    }

    // 16픽셀 블록마다 채널을 켜고 끈다. 치우친 자리를 더해 좌표가 음수가 되지 않는다.
    constexpr uint32 BlockShift = 4;
    constexpr int32 Bias = 1 << 16;
    const uint32 cellX = static_cast<uint32>(source.x + Bias) >> BlockShift;
    const uint32 cellY = static_cast<uint32>(source.y + Bias) >> BlockShift;
    for (uint32 channel = 0; channel < ColorChannels; ++channel) {
        texel.color[channel] = LatticeValue(channel + 1, cellX, cellY) < 0.5f ? 0.02f : 0.8f;
    }

    return texel;
}

// velocity를 주는 방법이다.
enum class VelocitySource {
    // 모든 픽셀에 값이 있다.
    Full,
    // 물체에만 값이 있고 배경은 쓰지 않은 표본이다. 배경은 카메라가 움직인 것이다.
    ObjectOnly,
    // 텍스처가 없고 카메라가 움직인 것이다.
    Camera,
    // 텍스처가 없고 카메라도 멈춘 것으로 알린다. 움직임은 optical flow만 안다.
    None
};

struct FrameDesc {
    const Scene* scene = nullptr;
    IntVec2 window = WindowSize;
    // 그린 프레임의 번호다. 시각은 frame × TicksPerFrame이다.
    int32 frame = 0;
    IntVec2 rectMin;
    IntVec2 rectSize = WindowSize;
    IntVec2 renderSize = WindowSize;
    // 장면 텍스처 안 view의 자리다. 앞쪽 여백에는 틀린 값을 채운다.
    IntVec2 viewMin;
    // 장면 층을 SDR view의 표시 형식(RGBA8UnormSrgb)으로 준다. 거짓이면 RGBA16Float다.
    bool srgbLayer = false;
    uint32 transferFunction = render::OpticalFlowTransferSdr;
    Vec2 luminance = Vec2(0.0f, 80.0f);
    VelocitySource velocity = VelocitySource::Full;
    // 렌즈 왜곡이다: 그림은 곧은 화면을 이만큼(픽셀) 옮긴 것이고 LUT가 그 이동을 담는다.
    int32 lensShift = 0;
    bool lensLut = true;
    bool reset = false;
    render::FrameInterpolationView view = render::FrameInterpolationView::Scene;
};

// 한 프레임 동안의 움직임(이전 − 현재)이다. 장면 사각형의 UV다.
Vec2 MotionOf(const FrameDesc& desc, IntVec2 step) noexcept {
    return Vec2(static_cast<float>(-TicksPerFrame * step.x) / static_cast<float>(desc.rectSize.x),
                static_cast<float>(-TicksPerFrame * step.y) / static_cast<float>(desc.rectSize.y));
}

// 배경의 움직임을 만드는 카메라다. 깊이와 상관없이 화면이 그만큼 옮겨진다.
Mat4d CameraMotion(const FrameDesc& desc) noexcept {
    Mat4d clipToPrevClip = Mat4d::Identity();
    if (desc.velocity == VelocitySource::Camera || desc.velocity == VelocitySource::ObjectOnly) {
        const Vec2 motion = MotionOf(desc, desc.scene->backgroundStep);
        clipToPrevClip.At(3, 0) = 2.0 * static_cast<double>(motion.x);
        clipToPrevClip.At(3, 1) = -2.0 * static_cast<double>(motion.y);
    }

    return clipToPrevClip;
}

// 장면 층을 RGBA8UnormSrgb 텍스처로 올린다. 읽으면 image의 선형 색(8 bit로 반올림한 것)이다.
bool UploadSrgbLayer(render::RenderGraph& graph, Allocator& allocator, const Image& image,
                     render::GraphTexture& out) noexcept {
    constexpr uint32 TexelBytes = 4;
    const IntVec2 size = image.Size();
    Array<uint8> bytes(allocator);
    if (!bytes.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y) * TexelBytes)) {
        return false;
    }

    uint8* target = bytes.Data();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < TexelBytes; ++channel) {
                const double value = static_cast<double>(image.At(x, y, channel));
                const double stored = channel < ColorChannels ? LinearToSrgb(value) : value;
                *target++ = static_cast<uint8>(math::Clamp(stored, 0.0, 1.0) * 255.0 + 0.5);
            }
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = graphics::PixelFormat::RGBA8UnormSrgb;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "InterpolationTestSrgbColor");
    if (!texture ||
        !graph.UploadTexture(texture.Value(), 0, Span<const uint8>(bytes.Data(), bytes.Size()))
             .IsOk()) {
        return false;
    }

    out = texture.Value();
    return true;
}

// 선형 색을 RGBA8UnormSrgb 텍스처가 담는 값으로 바꾼다.
void RoundToSrgbLayer(Image& image) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < ColorChannels; ++channel) {
                const double stored = LinearToSrgb(static_cast<double>(image.At(x, y, channel)));
                const int32 level = static_cast<int32>(math::Clamp(stored, 0.0, 1.0) * 255.0 + 0.5);
                image.Set(x, y, channel,
                          static_cast<float>(SrgbToLinear(static_cast<double>(level) / 255.0)));
            }
        }
    }
}

class Harness {
public:
    Harness(graphics::Device& device, Allocator& allocator, render::ShaderSet& shaders) noexcept
        : generated(allocator), current(allocator), previous(allocator), truth(allocator),
          allocator_(allocator), shaders_(shaders),
          session_(device, allocator, &InterpolationCheck), interpolation_(allocator),
          history_(allocator), depth_(allocator), velocity_(allocator), lut_(allocator),
          retired_(allocator) {
    }

    ~Harness() {
        history_.Release();
        InterpolationCheck(history_.IsEmpty(), "Release drops every history texture");
        RetireReleased();
    }

    // 프레임 하나를 돌리고 generated·current·previous·truth·hasGenerated를 채운다.
    bool Run(const FrameDesc& desc) noexcept {
        const int32 tick = desc.frame * TicksPerFrame;
        if (!Draw(desc, tick, current) || !Draw(desc, tick - TicksPerFrame, previous) ||
            !Draw(desc, tick - 1, truth) || !DrawGeometry(desc, tick)) {
            InterpolationCheck(false, "the frame inputs are built");
            return false;
        }

        // 층이 8 bit면 그 시각에 직접 그린 그림도 8 bit다.
        if (desc.srgbLayer) {
            RoundToSrgbLayer(current);
            RoundToSrgbLayer(previous);
            RoundToSrgbLayer(truth);
        }

        hasGenerated = false;
        FrameRun run{this, &desc};
        post_test::Captures captures;
        const bool ok = session_.Run(&Harness::AddFrame, &run, captures);
        RetireReleased();
        return ok;
    }

    // 틀린 입력을 넣은 결과가 InvalidArgument인가를 본다.
    void CheckRejections(const FrameDesc& desc) noexcept {
        const int32 tick = desc.frame * TicksPerFrame;
        if (!Draw(desc, tick, current) || !DrawGeometry(desc, tick)) {
            InterpolationCheck(false, "the rejected frame inputs are built");
            return;
        }

        FrameRun run{this, &desc};
        post_test::Captures captures;
        (void)session_.Run(&Harness::AddRejected, &run, captures);
        RetireReleased();
    }

    Image generated;
    Image current;
    Image previous;
    // 가운데 시각에 직접 그린 그림이다.
    Image truth;
    bool hasGenerated = false;

private:
    struct FrameRun {
        Harness* self = nullptr;
        const FrameDesc* desc = nullptr;
    };

    static bool Draw(const FrameDesc& desc, int32 tick, Image& image) noexcept {
        if (!image.Resize(desc.window, true)) {
            return false;
        }

        for (int32 y = 0; y < desc.window.y; ++y) {
            for (int32 x = 0; x < desc.window.x; ++x) {
                const IntVec2 local(x - desc.rectMin.x, y - desc.rectMin.y);
                const bool inside = local.x >= 0 && local.y >= 0 && local.x < desc.rectSize.x &&
                                    local.y < desc.rectSize.y;
                const Texel texel =
                    inside
                        ? SampleScene(*desc.scene, IntVec2(local.x + desc.lensShift, local.y), tick)
                        : Texel{};
                for (uint32 channel = 0; channel < ColorChannels; ++channel) {
                    image.Set(x, y, channel, inside ? texel.color[channel] : BorderColor[channel]);
                }

                image.Set(x, y, ColorChannels, 1.0f);
            }
        }

        return true;
    }

    // 깊이와 velocity는 곧은 화면의 값이다.
    bool DrawGeometry(const FrameDesc& desc, int32 tick) noexcept {
        const IntVec2 extent = desc.viewMin + desc.renderSize;
        if (!depth_.Resize(extent, false) || !velocity_.Resize(extent, true) ||
            !lut_.Resize(IntVec2(2, 2), true)) {
            return false;
        }

        for (int32 y = 0; y < extent.y; ++y) {
            for (int32 x = 0; x < extent.x; ++x) {
                const IntVec2 local(x - desc.viewMin.x, y - desc.viewMin.y);
                const bool inside = local.x >= 0 && local.y >= 0;
                Vec2 motion(0.25f, 0.25f);
                float depth = 1.0f;
                if (inside) {
                    // 렌더 픽셀의 가운데가 가리키는 장면 픽셀이다.
                    const IntVec2 position(
                        (2 * local.x + 1) * desc.rectSize.x / (2 * desc.renderSize.x),
                        (2 * local.y + 1) * desc.rectSize.y / (2 * desc.renderSize.y));
                    const Texel texel = SampleScene(*desc.scene, position, tick);
                    const bool written = desc.velocity != VelocitySource::ObjectOnly ||
                                         texel.depth != BackgroundDepth;
                    motion = written ? MotionOf(desc, texel.step)
                                     : Vec2(render::VelocityNotWrittenMarker, 0.0f);
                    depth = texel.depth;
                }

                depth_.Set(x, y, 0, depth);
                velocity_.Set(x, y, 0, motion.x);
                velocity_.Set(x, y, 1, motion.y);
                velocity_.Set(x, y, 2, 0.0f);
                velocity_.Set(x, y, 3, 0.0f);
            }
        }

        // 휜 화면에서 곧은 화면으로 가는 이동(zw)이다. 픽셀로 자를 때 모자라지 않게 조금 더한다.
        constexpr float RoundingMargin = 0.25f;
        const float shift = desc.lensShift == 0
                                ? 0.0f
                                : (static_cast<float>(desc.lensShift) + RoundingMargin) /
                                      static_cast<float>(desc.rectSize.x);
        for (int32 y = 0; y < 2; ++y) {
            for (int32 x = 0; x < 2; ++x) {
                lut_.Set(x, y, 0, -shift);
                lut_.Set(x, y, 1, 0.0f);
                lut_.Set(x, y, 2, shift);
                lut_.Set(x, y, 3, 0.0f);
            }
        }

        return true;
    }

    bool MakeInputs(render::RenderGraph& graph, const FrameDesc& desc,
                    render::FrameInterpolationInputs& inputs) noexcept {
        const bool uploaded =
            desc.srgbLayer
                ? UploadSrgbLayer(graph, allocator_, current, inputs.sceneColor)
                : Upload(graph, allocator_, current, "InterpolationTestColor", inputs.sceneColor);
        if (!uploaded ||
            !Upload(graph, allocator_, depth_, "InterpolationTestDepth", inputs.depth)) {
            return false;
        }

        const bool hasVelocity =
            desc.velocity == VelocitySource::Full || desc.velocity == VelocitySource::ObjectOnly;
        if (hasVelocity &&
            !Upload(graph, allocator_, velocity_, "InterpolationTestVelocity", inputs.velocity)) {
            return false;
        }

        if (desc.lensShift != 0 && desc.lensLut &&
            !Upload(graph, allocator_, lut_, "InterpolationTestLensLut",
                    inputs.lensDistortionLut)) {
            return false;
        }

        inputs.sceneColorFormat = desc.srgbLayer ? graphics::PixelFormat::RGBA8UnormSrgb
                                                 : graphics::PixelFormat::RGBA16Float;
        inputs.windowSize = desc.window;
        inputs.sceneRectMin = desc.rectMin;
        inputs.sceneRectSize = desc.rectSize;
        inputs.viewRectMin = desc.viewMin;
        inputs.renderSize = desc.renderSize;
        inputs.clipToPrevClip = CameraMotion(desc);
        inputs.nearPlane = NearPlane;
        inputs.tanHalfFov =
            Vec2(1.0f, static_cast<float>(desc.rectSize.y) / static_cast<float>(desc.rectSize.x));
        inputs.transferFunction = desc.transferFunction;
        inputs.luminance = desc.luminance;
        inputs.reset = desc.reset;
        inputs.view = desc.view;
        inputs.engineShaders = &shaders_;
        return true;
    }

    static bool AddFrame(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                         post_test::Captures& captures) noexcept {
        const FrameRun& run = *static_cast<FrameRun*>(user);
        Harness& self = *run.self;
        render::FrameInterpolationInputs inputs;
        if (!self.MakeInputs(graph, *run.desc, inputs)) {
            return false;
        }

        auto result = self.interpolation_.AddPasses(graph, cache, self.history_, inputs);
        if (!result) {
            return false;
        }

        self.hasGenerated = !result.Value().color.IsNull();
        return !self.hasGenerated ||
               captures.Add(result.Value().color, self.generated, run.desc->window, true);
    }

    static bool AddRejected(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                            post_test::Captures&) noexcept {
        const FrameRun& run = *static_cast<FrameRun*>(user);
        Harness& self = *run.self;
        render::FrameInterpolationInputs valid;
        if (!self.MakeInputs(graph, *run.desc, valid)) {
            return false;
        }

        const auto rejects = [&](const render::FrameInterpolationInputs& inputs) noexcept {
            auto result = self.interpolation_.AddPasses(graph, cache, self.history_, inputs);
            return !result && result.Error() == ErrorCode::InvalidArgument;
        };
        render::FrameInterpolationInputs inputs = valid;
        inputs.sceneColor = render::GraphTexture{};
        InterpolationCheck(rejects(inputs), "a missing scene layer is rejected");
        inputs = valid;
        inputs.depth = render::GraphTexture{};
        InterpolationCheck(rejects(inputs), "a missing depth is rejected");
        inputs = valid;
        inputs.engineShaders = nullptr;
        InterpolationCheck(rejects(inputs), "missing engine shaders are rejected");
        inputs = valid;
        inputs.sceneRectMin = IntVec2(1, 0);
        InterpolationCheck(rejects(inputs), "a scene rectangle outside the window is rejected");
        inputs = valid;
        inputs.renderSize = IntVec2(render::FrameInterpolationMinimumRenderSize - 1, WindowSize.y);
        InterpolationCheck(rejects(inputs), "a view below one tile is rejected");
        inputs = valid;
        inputs.nearPlane = 0.0f;
        InterpolationCheck(rejects(inputs), "a missing near plane is rejected");
        inputs = valid;
        inputs.transferFunction = 1;
        InterpolationCheck(rejects(inputs), "an unknown transfer function is rejected");
        inputs = valid;
        inputs.sceneColorFormat = graphics::PixelFormat::RGBA8Unorm;
        InterpolationCheck(rejects(inputs), "an unsupported scene layer format is rejected");
        // 거부한 입력은 그래프와 이력을 더럽히지 않으므로 같은 그래프가 올바른 입력을 받는다.
        return static_cast<bool>(self.interpolation_.AddPasses(graph, cache, self.history_, valid));
    }

    void RetireReleased() noexcept {
        retired_.Clear();
        history_.TakeRetiredHandles(retired_);
        for (const render::RenderHandle handle : retired_) {
            session_.Retire(handle);
        }
    }

    Allocator& allocator_;
    render::ShaderSet& shaders_;
    post_test::GraphSession session_;
    render::FrameInterpolation interpolation_;
    render::FrameGenerationHistory history_;
    Image depth_;
    Image velocity_;
    Image lut_;
    Array<render::RenderHandle> retired_;
};

struct Region {
    IntVec2 min;
    IntVec2 max;
};

// 두 그림의 차이다(한 채널의 평균과 최대). 유한하지 않은 값이 있으면 finite가 거짓이다.
struct Difference {
    double mean = 0.0;
    float largest = 0.0f;
    bool finite = true;
};

Difference Compare(const Image& image, const Image& expected, const Region& region) noexcept {
    Difference result;
    double sum = 0.0;
    uint32 count = 0;
    for (int32 y = region.min.y; y < region.max.y; ++y) {
        for (int32 x = region.min.x; x < region.max.x; ++x) {
            for (uint32 channel = 0; channel < ColorChannels; ++channel) {
                const float value = image.At(x, y, channel);
                const float error = PlatformMath::Abs(value - expected.At(x, y, channel));
                // NaN도 이 비교에서 거짓이다.
                result.finite = result.finite && PlatformMath::Abs(value) < 65504.0f;
                result.largest = math::Max(result.largest, error);
                sum += static_cast<double>(error);
                ++count;
            }
        }
    }

    result.mean = count == 0 ? 0.0 : sum / static_cast<double>(count);
    return result;
}

Region WholeWindow() noexcept {
    return Region{IntVec2(0, 0), WindowSize};
}

// 장면 사각형에서 가장자리 margin을 뺀 안쪽이다. 가장자리는 화면 밖에서 들어오는 색이라 맞출 수
// 없다.
Region Interior(const FrameDesc& frame, int32 margin) noexcept {
    return Region{IntVec2(frame.rectMin.x + margin, frame.rectMin.y + margin),
                  IntVec2(frame.rectMin.x + frame.rectSize.x - margin,
                          frame.rectMin.y + frame.rectSize.y - margin)};
}

void CheckSameImage(const Image& image, const Image& expected, const Region& region,
                    float tolerance, const char* what) noexcept {
    const Difference difference = Compare(image, expected, region);
    if (!difference.finite || difference.largest > tolerance) {
        printf("    frame interpolation difference: mean %.5f, largest %.5f%s\n", difference.mean,
               static_cast<double>(difference.largest), difference.finite ? "" : ", not finite");
    }

    InterpolationCheck(difference.finite && difference.largest <= tolerance, what);
}

// 앞 그림을 그대로 다시 보인 것과 비교한 오차의 비다. 0이면 정답과 같다.
double RelativeError(const Harness& harness, const Region& region) noexcept {
    const Difference generated = Compare(harness.generated, harness.truth, region);
    const Difference repeated = Compare(harness.previous, harness.truth, region);
    InterpolationCheck(generated.finite, "every generated color is finite");
    InterpolationCheck(repeated.mean > 0.0, "the scene moves between the two frames");
    return repeated.mean > 0.0 ? generated.mean / repeated.mean : 1.0;
}

void CheckRelativeError(const Harness& harness, const Region& region, double limit,
                        const char* what) noexcept {
    const double error = RelativeError(harness, region);
    if (!(error <= limit)) {
        printf("    frame interpolation error is %.4f of the repeated frame (limit %.4f)\n", error,
               limit);
    }

    InterpolationCheck(error <= limit, what);
}

// 다시 시작한 프레임은 생성하지 않고, 그 뒤로는 count번 모두 생성한다. frame은 마지막에 돌린
// 프레임으로 바뀐다.
bool Restart(Harness& harness, FrameDesc& frame, uint32 count) noexcept {
    frame.reset = true;
    if (!harness.Run(frame)) {
        return false;
    }

    InterpolationCheck(!harness.hasGenerated, "a restarted frame generates nothing");
    frame.reset = false;
    for (uint32 index = 0; index < count; ++index) {
        ++frame.frame;
        if (!harness.Run(frame)) {
            return false;
        }

        InterpolationCheck(harness.hasGenerated, "a frame with a history generates one");
    }

    return true;
}

// 멈춘 장면의 생성 프레임은 그린 프레임과 같다. optical flow를 섞기 시작한 뒤에도 그렇다.
bool CheckStill(Harness& harness, const Scene& scene) noexcept {
    FrameDesc frame;
    frame.scene = &scene;
    if (!Restart(harness, frame, 1)) {
        return false;
    }

    CheckSameImage(harness.generated, harness.current, WholeWindow(), SameColor,
                   "the first generated still frame equals the rendered frame");
    for (uint32 index = 0; index < FlowBlendFrame + 1; ++index) {
        ++frame.frame;
        if (!harness.Run(frame)) {
            return false;
        }
    }

    CheckSameImage(harness.generated, harness.current, WholeWindow(), SameColor,
                   "a generated still frame equals the rendered frame");

    // 진단 그림이다. 멈춘 장면의 움직임은 회색이고, 두 프레임 모두에서 보인다.
    ++frame.frame;
    frame.view = render::FrameInterpolationView::Motion;
    if (!harness.Run(frame)) {
        return false;
    }

    constexpr int32 Center = 100;
    bool gray = true;
    for (uint32 channel = 0; channel < ColorChannels; ++channel) {
        gray = gray &&
               PlatformMath::Abs(harness.generated.At(Center, Center, channel) - 0.5f) <= SameColor;
    }

    InterpolationCheck(gray, "the motion view of a still scene is gray");
    ++frame.frame;
    frame.view = render::FrameInterpolationView::Disocclusion;
    if (!harness.Run(frame)) {
        return false;
    }

    InterpolationCheck(harness.generated.At(Center, Center, 0) == 1.0f &&
                           harness.generated.At(Center, Center, 1) == 1.0f &&
                           harness.generated.At(Center, Center, 2) == 0.0f,
                       "the disocclusion view of a still scene shows both frames");
    return true;
}

// 화면 전체가 함께 움직인다. 렌더 크기와 view의 자리가 바뀌어도 이력은 이어진다.
bool CheckUniformMotion(Harness& harness, const Pattern& pattern) noexcept {
    Scene scene;
    scene.background = &pattern;
    scene.backgroundStep = IntVec2(6, -3);
    FrameDesc frame;
    frame.scene = &scene;
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    constexpr int32 Margin = 24;
    constexpr double Limit = 0.05;
    CheckRelativeError(harness, Interior(frame, Margin), Limit,
                       "a moving scene is close to the middle frame");
    ++frame.frame;
    frame.renderSize = IntVec2(427, 240);
    frame.viewMin = IntVec2(13, 5);
    if (!harness.Run(frame)) {
        return false;
    }

    InterpolationCheck(harness.hasGenerated, "a new render size keeps the history");
    CheckRelativeError(harness, Interior(frame, Margin), Limit,
                       "a scene below the window resolution is close to the middle frame");

    // 진단 그림의 색은 회색에서 (이전 − 현재) 픽셀 수 ÷ 128만큼 벗어난다.
    ++frame.frame;
    frame.view = render::FrameInterpolationView::Motion;
    if (!harness.Run(frame)) {
        return false;
    }

    constexpr float PixelsPerColor = 128.0f;
    const IntVec2 center(WindowSize.x / 2, WindowSize.y / 2);
    const float expected[ColorChannels] = {
        0.5f - static_cast<float>(TicksPerFrame * scene.backgroundStep.x) / PixelsPerColor,
        0.5f - static_cast<float>(TicksPerFrame * scene.backgroundStep.y) / PixelsPerColor, 0.5f};
    bool same = true;
    for (uint32 channel = 0; channel < ColorChannels; ++channel) {
        const float value = harness.generated.At(center.x, center.y, channel);
        same = same && PlatformMath::Abs(value - expected[channel]) <= SameColor;
    }

    InterpolationCheck(same, "the motion view shows the motion of the scene");
    return true;
}

// 물체만 velocity를 쓰고 배경은 카메라의 움직임으로 채운다. velocity가 아예 없는 프레임도 이어진다.
bool CheckCameraMotion(Harness& harness, const Pattern& dark, const Pattern& bright) noexcept {
    Scene scene;
    scene.background = &dark;
    scene.backgroundStep = IntVec2(-4, 3);
    scene.object = &bright;
    scene.objectStep = IntVec2(8, 4);
    scene.objectMin = IntVec2(180, 100);
    scene.objectSize = IntVec2(160, 120);
    FrameDesc frame;
    frame.scene = &scene;
    frame.velocity = VelocitySource::ObjectOnly;
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    constexpr int32 Margin = 24;
    CheckRelativeError(harness, Interior(frame, Margin), 0.05,
                       "pixels without velocity follow the camera");
    scene.object = nullptr;
    frame.velocity = VelocitySource::Camera;
    if (!Restart(harness, frame, 1)) {
        return false;
    }

    CheckRelativeError(harness, Interior(frame, Margin), 0.05,
                       "a scene without a velocity texture follows the camera");
    return true;
}

// 창살 사이의 배경은 두 프레임 모두에서 창살에 가려 있다. 색을 둘레에서 채운다.
bool CheckHoles(Harness& harness, const Pattern& dark, const Pattern& bright) noexcept {
    Scene scene;
    scene.background = &dark;
    scene.object = &bright;
    scene.objectStep = IntVec2(24, 0);
    scene.objectMin = IntVec2(60, 60);
    scene.objectSize = IntVec2(480, 240);
    scene.objectPeriod = 60;
    scene.objectGap = 20;
    FrameDesc frame;
    frame.scene = &scene;
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    // 가운데 시각의 셋째 틈이다. 채우지 않으면 앞 그림을 되풀이한 오차의 0.37배가 남는다.
    constexpr int32 Margin = 8;
    constexpr int32 GapIndex = 3;
    const int32 middle = frame.frame * TicksPerFrame - 1;
    const int32 left = scene.objectMin.x + scene.objectStep.x * middle +
                       (GapIndex + 1) * scene.objectPeriod - scene.objectGap;
    const Region gap{
        IntVec2(left, scene.objectMin.y + Margin),
        IntVec2(left + scene.objectGap, scene.objectMin.y + scene.objectSize.y - Margin)};
    CheckRelativeError(harness, gap, 0.2, "a hole hidden in both frames is filled");
    return true;
}

// 가장 작은 창과, 블록과 묶음의 크기로 나누어떨어지지 않는 창이다. 창 크기가 바뀌면 다시 시작한다.
bool CheckSizes(Harness& harness, const Pattern& pattern) noexcept {
    struct SizeCase {
        IntVec2 window;
        IntVec2 render;
        int32 margin;
    };
    constexpr int32 Minimum = render::OpticalFlowMinimumSize;
    constexpr int32 MinimumRender = render::FrameInterpolationMinimumRenderSize;
    const SizeCase cases[] = {
        {IntVec2(Minimum, Minimum), IntVec2(MinimumRender, MinimumRender), 20},
        {IntVec2(Minimum, Minimum), IntVec2(33, Minimum), 20},
        {IntVec2(333, 201), IntVec2(167, 101), 24},
        {IntVec2(333, 201), IntVec2(333, 201), 24},
    };
    Scene scene;
    scene.background = &pattern;
    scene.backgroundStep = IntVec2(6, -3);
    IntVec2 previousWindow = WindowSize;
    for (const SizeCase& size : cases) {
        FrameDesc frame;
        frame.scene = &scene;
        frame.window = size.window;
        frame.rectSize = size.window;
        frame.renderSize = size.render;
        // reset 없이 창 크기만 바꾼다. 같은 창에서 렌더 크기만 바뀌면 이어진다.
        if (!harness.Run(frame)) {
            return false;
        }

        InterpolationCheck(harness.hasGenerated == (previousWindow == size.window),
                           "only a new window size restarts");
        previousWindow = size.window;
        for (uint32 index = 0; index < 2; ++index) {
            ++frame.frame;
            if (!harness.Run(frame)) {
                return false;
            }
        }

        CheckRelativeError(harness, Interior(frame, size.margin), 0.05,
                           "a window of an odd size is close to the middle frame");
    }

    return true;
}

// 멈춘 배경 앞에서 가까운 물체가 움직인다. 물체 둘레에는 한 프레임에서만 보이는 배경이 있다.
bool CheckMovingObject(Harness& harness, const Pattern& dark, const Pattern& bright) noexcept {
    Scene scene;
    scene.background = &dark;
    scene.object = &bright;
    scene.objectStep = IntVec2(8, 4);
    scene.objectMin = IntVec2(180, 100);
    scene.objectSize = IntVec2(160, 120);
    FrameDesc frame;
    frame.scene = &scene;
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    constexpr int32 Margin = 24;
    const int32 tick = frame.frame * TicksPerFrame;
    const IntVec2 object(scene.objectMin.x + scene.objectStep.x * tick,
                         scene.objectMin.y + scene.objectStep.y * tick);
    const Region around{
        IntVec2(object.x - 2 * Margin, object.y - Margin),
        IntVec2(object.x + scene.objectSize.x + Margin, object.y + scene.objectSize.y + Margin)};
    CheckRelativeError(harness, around, 0.08, "a moving object is close to the middle frame");
    return true;
}

// velocity가 없는 움직임은 optical flow가 맡는다. 이력을 비운 뒤 열 번째 생성 프레임부터 섞는다.
bool CheckFlowMotion(Harness& harness, IntVec2 rectMin, IntVec2 rectSize) noexcept {
    Scene scene;
    scene.backgroundStep = IntVec2(12, 0);
    FrameDesc frame;
    frame.scene = &scene;
    frame.rectMin = rectMin;
    frame.rectSize = rectSize;
    frame.renderSize = rectSize;
    frame.velocity = VelocitySource::None;
    if (!Restart(harness, frame, FlowBlendFrame - 1)) {
        return false;
    }

    constexpr int32 Margin = 48;
    const Region inside = Interior(frame, Margin);
    const double before = RelativeError(harness, inside);
    ++frame.frame;
    if (!harness.Run(frame)) {
        return false;
    }

    // 두 그림의 같은 자리 색이 비슷하면 FFX1은 게임 움직임(0)의 색을 남긴다. 그래서 움직임이
    // 정확해도 오차는 0.48배쯤이다(CPU로 옮긴 계산). 창과 사각형의 배율이 틀리면 0.67배다.
    constexpr double FlowShare = 0.57;
    const double after = RelativeError(harness, inside);
    if (!(after <= FlowShare * before)) {
        printf("    frame interpolation without velocity: %.4f before and %.4f after the optical "
               "flow is used\n",
               before, after);
    }

    InterpolationCheck(after <= FlowShare * before,
                       "optical flow finds the motion without velocity");
    return true;
}

// 장면이 창보다 작다. 사각형 밖은 그린 프레임 그대로이고 안쪽 움직임의 배율이 맞다.
bool CheckSceneRect(Harness& harness, const Pattern& pattern) noexcept {
    Scene scene;
    scene.background = &pattern;
    scene.backgroundStep = IntVec2(-6, 4);
    FrameDesc frame;
    frame.scene = &scene;
    frame.rectMin = IntVec2(96, 40);
    frame.rectSize = IntVec2(448, 280);
    frame.renderSize = IntVec2(224, 140);
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    CheckRelativeError(harness, Interior(frame, 24), 0.05,
                       "a scene inside a rectangle moves by the right amount");
    const IntVec2 end = frame.rectMin + frame.rectSize;
    const Region outside[] = {
        {IntVec2(0, 0), IntVec2(WindowSize.x, frame.rectMin.y)},
        {IntVec2(0, end.y), WindowSize},
        {IntVec2(0, 0), IntVec2(frame.rectMin.x, WindowSize.y)},
        {IntVec2(end.x, 0), WindowSize},
    };
    for (const Region& region : outside) {
        CheckSameImage(harness.generated, harness.current, region, SameColor,
                       "the window outside the scene equals the rendered frame");
    }

    return CheckFlowMotion(harness, frame.rectMin, frame.rectSize);
}

// 장면이 바뀌거나 다시 시작하면 앞 장면의 색이 섞이지 않는다.
bool CheckCut(Harness& harness, const Pattern& dark, const Pattern& bright) noexcept {
    Scene first;
    first.background = &dark;
    Scene second;
    second.background = &bright;
    FrameDesc frame;
    frame.scene = &first;
    // optical flow를 쓰는 프레임까지 간 뒤에 바꾼다.
    if (!Restart(harness, frame, render::OpticalFlowWarmupFrames + 1)) {
        return false;
    }

    // 하네스의 previous는 새 장면으로 그린 것이라 여기서는 쓰지 않는다. GPU의 이력은 앞 장면이다.
    frame.scene = &second;
    ++frame.frame;
    if (!harness.Run(frame)) {
        return false;
    }

    CheckSameImage(harness.generated, harness.current, WholeWindow(), SameColor,
                   "a scene change shows the new scene");
    frame.scene = &first;
    if (!Restart(harness, frame, 1)) {
        return false;
    }

    CheckSameImage(harness.generated, harness.current, WholeWindow(), SameColor,
                   "a restarted history has no color of the old scene");
    return true;
}

// 그림만 옆으로 밀린 화면이다. LUT의 zw를 주면 물체의 움직임이 물체의 자리에 맞는다.
bool CheckLens(Harness& harness, const Pattern& dark, const Pattern& bright) noexcept {
    Scene scene;
    scene.background = &dark;
    scene.object = &bright;
    scene.objectStep = IntVec2(0, 8);
    scene.objectMin = IntVec2(240, 40);
    scene.objectSize = IntVec2(160, 160);
    FrameDesc frame;
    frame.scene = &scene;
    frame.lensShift = 40;
    double errors[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        // 앞 시험은 LUT 없이 끝났다. LUT를 주고 빼는 것만으로도 이력이 다시 시작한다.
        frame.lensLut = index == 0;
        frame.frame = 0;
        if (!harness.Run(frame)) {
            return false;
        }

        InterpolationCheck(!harness.hasGenerated, "turning the lens distortion on or off restarts");
        frame.frame = 1;
        if (!harness.Run(frame)) {
            return false;
        }

        const int32 objectX = scene.objectMin.x - frame.lensShift;
        errors[index] =
            RelativeError(harness, Region{IntVec2(objectX - frame.lensShift, scene.objectMin.y),
                                          IntVec2(objectX + scene.objectSize.x + frame.lensShift,
                                                  scene.objectMin.y + scene.objectSize.y + 2 * 8)});
    }

    if (!(errors[0] <= 0.5 * errors[1])) {
        printf("    frame interpolation with lens distortion: %.4f without and %.4f with the "
               "table\n",
               errors[1], errors[0]);
    }

    InterpolationCheck(errors[0] <= 0.5 * errors[1],
                       "the lens distortion table puts the motion where the image is");
    return true;
}

// scRGB 창에서는 1.0보다 밝은 색과 음수 색도 그대로 나온다.
bool CheckScRgb(Harness& harness, const Pattern& bright) noexcept {
    constexpr float Brightness = 8.0f;
    Scene scene;
    scene.background = &bright;
    scene.scale[0] = Brightness;
    scene.scale[1] = Brightness;
    scene.scale[2] = -0.1f * Brightness;
    FrameDesc frame;
    frame.scene = &scene;
    frame.transferFunction = render::OpticalFlowTransferScRgb;
    frame.luminance = Vec2(0.0f, 80.0f * Brightness);
    if (!harness.Run(frame)) {
        return false;
    }

    InterpolationCheck(!harness.hasGenerated, "a new transfer function restarts");
    for (uint32 index = 0; index < FlowBlendFrame + 1; ++index) {
        ++frame.frame;
        if (!harness.Run(frame)) {
            return false;
        }
    }

    CheckSameImage(harness.generated, harness.current, WholeWindow(), SameColor * Brightness,
                   "a still scRGB frame keeps its colors");
    scene.backgroundStep = IntVec2(6, -3);
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    CheckRelativeError(harness, Interior(frame, 24), 0.05,
                       "a moving scRGB scene is close to the middle frame");
    return true;
}

// SDR 창의 장면 층(RGBA8UnormSrgb)으로도 이력을 쌓고 생성한다. 형식이 바뀐 프레임은 다시 시작한다.
bool CheckSrgbLayer(Harness& harness, const Pattern& pattern) noexcept {
    Scene scene;
    scene.background = &pattern;
    FrameDesc frame;
    frame.scene = &scene;
    if (!Restart(harness, frame, 1)) {
        return false;
    }

    ++frame.frame;
    frame.srgbLayer = true;
    if (!harness.Run(frame)) {
        return false;
    }

    InterpolationCheck(!harness.hasGenerated, "a new scene layer format restarts");
    ++frame.frame;
    if (!harness.Run(frame)) {
        return false;
    }

    InterpolationCheck(harness.hasGenerated, "an sRGB scene layer keeps a history");
    CheckSameImage(harness.generated, harness.current, WholeWindow(), SameColor,
                   "a still frame of an sRGB scene layer keeps its colors");
    scene.backgroundStep = IntVec2(6, -3);
    if (!Restart(harness, frame, 2)) {
        return false;
    }

    CheckRelativeError(harness, Interior(frame, 24), 0.05,
                       "a moving sRGB scene layer is close to the middle frame");
    return true;
}

} // namespace

uint32 RunFrameInterpolationChecks(const char* name, graphics::Device& device,
                                   Allocator& allocator) noexcept {
    interpolationFailures = 0;
    interpolationBackend = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        InterpolationCheck(false, "the active engine shader set is ready");
        return interpolationFailures;
    }

    if (!render::FrameInterpolation::IsSupported(device.Caps(), *set)) {
        // D3D11과 OpenGL ES는 프레임 생성을 받지 않는다(57.3절 D12). 다른 장치는 받아야 한다.
        const graphics::Backend backend = device.Info().backend;
        InterpolationCheck(backend == graphics::Backend::OpenGL ||
                               backend == graphics::Backend::D3D11,
                           "the device supports frame interpolation");
        printf("  [SKIP] %s: frame interpolation is not supported\n", name);
        return interpolationFailures;
    }

    // 두 그림은 밝기 범위가 달라 히스토그램이 다르다.
    Pattern dark(allocator);
    Pattern bright(allocator);
    if (!dark.Build(1, WindowSize, 0.0f, 0.4f) || !bright.Build(101, WindowSize, 0.5f, 0.5f)) {
        InterpolationCheck(false, "the test patterns are built");
        return interpolationFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        Harness harness(device, allocator, *set);
        Scene still;
        still.background = &dark;
        const bool ran = CheckStill(harness, still) && CheckUniformMotion(harness, dark) &&
                         CheckMovingObject(harness, dark, bright) &&
                         CheckCameraMotion(harness, dark, bright) &&
                         CheckHoles(harness, dark, bright) &&
                         CheckFlowMotion(harness, IntVec2(0, 0), WindowSize) &&
                         CheckSceneRect(harness, dark) && CheckCut(harness, dark, bright) &&
                         CheckLens(harness, dark, bright) && CheckSizes(harness, dark) &&
                         CheckScRgb(harness, bright) && CheckSrgbLayer(harness, bright);
        InterpolationCheck(ran, "every frame runs");
        FrameDesc rejected;
        rejected.scene = &still;
        harness.CheckRejections(rejected);
    }

    InterpolationCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  [%s] %s frame interpolation\n", interpolationFailures == 0 ? "PASS" : "FAIL", name);
    return interpolationFailures;
}

} // namespace sandbox
