#include "OpticalFlowSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Renderer/OpticalFlow.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;
using post_test::Image;

uint32 opticalFlowFailures = 0;
const char* opticalFlowBackend = "";

void OpticalFlowCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++opticalFlowFailures;
        printf("  [FAIL] %s: optical flow: %s\n", opticalFlowBackend, what);
    }
}

constexpr IntVec2 WindowSize(1280, 720);
// 큰 이동을 보는 창이다. 720p에서는 가장 거친 단계의 블록이 여섯 개뿐이라 300픽셀이 넘는 이동을
// 알고리즘이 찾지 못한다.
constexpr IntVec2 LargeWindowSize(1920, 1080);
// 그림을 옮길 수 있는 가장 먼 자리다. 잡음은 이 둘레까지 미리 만든다.
constexpr IntVec2 LargestOffset(512, 256);
constexpr int32 BlockSize = static_cast<int32>(render::OpticalFlowBlockSize);
// 장면이 바뀐 뒤 움직임을 0으로 두는 프레임 수다(판정 bit 넷).
constexpr uint32 SceneChangeFrames = 4;
// 장면 바뀜 값이다. 멈춘 그림은 앞 히스토그램과 같아 0이고, 다른 그림으로 바뀌면 1에 가깝다.
constexpr float StillSceneChange = 0.01f;
constexpr float CutSceneChange = 0.9f;
// 장면 바뀜 텍스처에서 끝난 묶음을 세는 칸이다. 마지막 묶음이 0으로 되돌린다.
constexpr uint32 FinishedGroupSlot = 2;
// scRGB의 1.0에 해당하는 휘도(nit)다.
constexpr float ScRgbWhite = 80.0f;

// 자리마다의 [0, 1) 난수다.
float LatticeValue(uint32 seed, uint32 x, uint32 y) noexcept {
    uint32 value = seed * 0x9E3779B1u ^ x * 0x85EBCA77u ^ y * 0xC2B2AE3Du;
    value = (value ^ (value >> 15)) * 0x2C1B3C6Du;
    value = (value ^ (value >> 12)) * 0x297A2D39u;
    value ^= value >> 15;
    return static_cast<float>(value >> 8) / 16777216.0f;
}

// 주기가 2배씩 커지는 value noise의 합이다. 거친 단계의 검색도 무늬를 보도록 낮은 주파수를 넣는다.
float NoiseValue(uint32 seed, int32 x, int32 y) noexcept {
    constexpr uint32 FirstShift = 2;
    constexpr uint32 LastShift = 8;
    float sum = 0.0f;
    for (uint32 shift = FirstShift; shift <= LastShift; ++shift) {
        const uint32 cellX = static_cast<uint32>(x) >> shift;
        const uint32 cellY = static_cast<uint32>(y) >> shift;
        const float period = static_cast<float>(1u << shift);
        const float blendX =
            static_cast<float>(static_cast<uint32>(x) & ((1u << shift) - 1)) / period;
        const float blendY =
            static_cast<float>(static_cast<uint32>(y) & ((1u << shift) - 1)) / period;
        const uint32 octave = seed + shift;
        const float upper = math::Lerp(LatticeValue(octave, cellX, cellY),
                                       LatticeValue(octave, cellX + 1, cellY), blendX);
        const float lower = math::Lerp(LatticeValue(octave, cellX, cellY + 1),
                                       LatticeValue(octave, cellX + 1, cellY + 1), blendX);
        sum += math::Lerp(upper, lower, blendY);
    }

    return sum / static_cast<float>(LastShift - FirstShift + 1);
}

// 창보다 큰 잡음 그림이다. 창은 이 그림의 offset 자리를 보여 준다.
class Pattern {
public:
    explicit Pattern(Allocator& allocator) noexcept : values_(allocator) {
    }

    // brightness는 그림의 밝기 범위 [low, low + range]다. 두 그림의 히스토그램을 다르게 만든다.
    bool Build(uint32 seed, IntVec2 window, float low, float range) noexcept {
        size_ = window + LargestOffset;
        if (!values_.TryResize(static_cast<usize>(size_.x) * static_cast<usize>(size_.y))) {
            return false;
        }

        usize index = 0;
        for (int32 y = 0; y < size_.y; ++y) {
            for (int32 x = 0; x < size_.x; ++x) {
                values_[index++] = low + range * NoiseValue(seed, x, y);
            }
        }

        return true;
    }

    float At(int32 x, int32 y) const noexcept {
        return values_[static_cast<usize>(y) * static_cast<usize>(size_.x) + static_cast<usize>(x)];
    }

private:
    IntVec2 size_;
    Array<float> values_;
};

struct FrameDesc {
    const Pattern* pattern = nullptr;
    // 창 왼쪽 위가 보여 주는 그림의 자리다. 이번 자리 − 앞 자리가 움직임(이번 → 앞)이다.
    IntVec2 offset;
    IntVec2 size = WindowSize;
    uint32 transferFunction = render::OpticalFlowTransferSdr;
    // scRGB의 (최소, 최대) 휘도(nit)다.
    Vec2 luminance = Vec2(0.0f, ScRgbWhite);
    bool reset = false;
};

// 엔진의 검색과 groupshared를 강제한 검색을 같은 입력으로 나란히 돌린다.
class Harness {
public:
    Harness(graphics::Device& device, Allocator& allocator, render::ShaderSet& shaders) noexcept
        : flow(allocator), forcedFlow(allocator), allocator_(allocator), shaders_(shaders),
          session_(device, allocator, &OpticalFlowCheck), engine_(allocator),
          forced_(allocator, ForcedSearchType), history_(allocator), forcedHistory_(allocator),
          color_(allocator), sceneChange_(allocator), retired_(allocator) {
    }

    ~Harness() {
        history_.Release();
        forcedHistory_.Release();
        OpticalFlowCheck(history_.IsEmpty() && forcedHistory_.IsEmpty(),
                         "Release drops every history texture");
        RetireReleased();
    }

    // 프레임 하나를 돌리고 flow·forcedFlow·sceneChange·changeHistory·frameIndex를 채운다.
    bool Run(const FrameDesc& desc) noexcept {
        if (!BuildColor(desc)) {
            OpticalFlowCheck(false, "the frame color is built");
            return false;
        }

        FrameRun run{this, &desc};
        post_test::Captures captures;
        const bool ok = session_.Run(&Harness::AddFrame, &run, captures);
        RetireReleased();
        if (ok) {
            CheckSame();
            ReadSceneChange();
        }

        return ok;
    }

    // 틀린 입력을 넣은 결과가 InvalidArgument인가를 본다.
    void CheckRejections(const FrameDesc& desc) noexcept {
        if (!BuildColor(desc)) {
            OpticalFlowCheck(false, "the rejected frame color is built");
            return;
        }

        FrameRun run{this, &desc};
        post_test::Captures captures;
        (void)session_.Run(&Harness::AddRejected, &run, captures);
    }

    Image flow;
    Image forcedFlow;
    // 이번 프레임의 장면 바뀜 값([0, 1])이다.
    float sceneChange = 0.0f;
    // 움직임을 막는 마지막 네 프레임의 판정 bit다(bit 0이 이번 프레임).
    uint32 changeHistory = 0;
    uint32 frameIndex = 0;

private:
    static constexpr shader::ShaderTypeName ForcedSearchType{
        "EngineShaderOpticalFlowSearchProbe",
        shader::ShaderTypeNameHash("EngineShaderOpticalFlowSearchProbe")};

    struct FrameRun {
        Harness* self = nullptr;
        const FrameDesc* desc = nullptr;
    };

    bool BuildColor(const FrameDesc& desc) noexcept {
        if (!color_.Resize(desc.size, true)) {
            return false;
        }

        for (int32 y = 0; y < desc.size.y; ++y) {
            for (int32 x = 0; x < desc.size.x; ++x) {
                const float value = desc.pattern->At(x + desc.offset.x, y + desc.offset.y);
                for (uint32 channel = 0; channel < 3; ++channel) {
                    color_.Set(x, y, channel, value);
                }

                color_.Set(x, y, 3, 1.0f);
            }
        }

        return true;
    }

    render::OpticalFlowInputs InputsOf(const FrameDesc& desc, render::GraphTexture color) noexcept {
        render::OpticalFlowInputs inputs;
        inputs.color = color;
        inputs.size = desc.size;
        inputs.transferFunction = desc.transferFunction;
        inputs.luminance = desc.luminance;
        inputs.reset = desc.reset;
        inputs.engineShaders = &shaders_;
        return inputs;
    }

    static bool AddFrame(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                         post_test::Captures& captures) noexcept {
        const FrameRun& run = *static_cast<FrameRun*>(user);
        Harness& self = *run.self;
        render::GraphTexture color;
        if (!Upload(graph, self.allocator_, self.color_, "OpticalFlowTestColor", color)) {
            return false;
        }

        const render::OpticalFlowInputs inputs = self.InputsOf(*run.desc, color);
        auto engine = self.engine_.AddPasses(graph, cache, self.history_, inputs);
        auto forced = self.forced_.AddPasses(graph, cache, self.forcedHistory_, inputs);
        if (!engine || !forced) {
            return false;
        }

        self.frameIndex = engine.Value().frameIndex;
        return captures.AddUint(
                   engine.Value().sceneChange, self.sceneChange_,
                   IntVec2(static_cast<int32>(render::OpticalFlowSceneChangeWidth), 1)) &&
               captures.AddShortPair(engine.Value().flow, self.flow, engine.Value().flowSize) &&
               captures.AddShortPair(forced.Value().flow, self.forcedFlow, forced.Value().flowSize);
    }

    static bool AddRejected(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                            post_test::Captures& captures) noexcept {
        const FrameRun& run = *static_cast<FrameRun*>(user);
        Harness& self = *run.self;
        render::GraphTexture color;
        if (!Upload(graph, self.allocator_, self.color_, "OpticalFlowTestColor", color)) {
            return false;
        }

        const render::OpticalFlowInputs valid = self.InputsOf(*run.desc, color);
        const auto rejects = [&](const render::OpticalFlowInputs& inputs) noexcept {
            auto result = self.engine_.AddPasses(graph, cache, self.history_, inputs);
            return !result && result.Error() == ErrorCode::InvalidArgument;
        };
        render::OpticalFlowInputs inputs = valid;
        inputs.color = render::GraphTexture{};
        OpticalFlowCheck(rejects(inputs), "a missing color is rejected");
        inputs = valid;
        inputs.engineShaders = nullptr;
        OpticalFlowCheck(rejects(inputs), "missing engine shaders are rejected");
        inputs = valid;
        inputs.size = IntVec2(render::OpticalFlowMinimumSize - 1, WindowSize.y);
        OpticalFlowCheck(rejects(inputs), "a window below 64 pixels is rejected");
        inputs = valid;
        inputs.transferFunction = 1;
        OpticalFlowCheck(rejects(inputs), "an unknown transfer function is rejected");
        inputs = valid;
        inputs.transferFunction = render::OpticalFlowTransferScRgb;
        inputs.luminance = Vec2(1.0f, 1.0f);
        OpticalFlowCheck(rejects(inputs), "an empty scRGB luminance range is rejected");
        // 거부한 입력은 그래프를 더럽히지 않으므로 같은 그래프가 올바른 입력을 받는다.
        auto accepted = self.engine_.AddPasses(graph, cache, self.history_, valid);
        return accepted &&
               captures.AddShortPair(accepted.Value().flow, self.flow, accepted.Value().flowSize);
    }

    uint32 SceneChangeSlot(uint32 slot) const noexcept {
        const int32 x = static_cast<int32>(slot);
        return static_cast<uint32>(sceneChange_.At(x, 0, 0)) |
               static_cast<uint32>(sceneChange_.At(x, 0, 1)) << 16;
    }

    void ReadSceneChange() noexcept {
        const uint32 bits = SceneChangeSlot(render::OpticalFlowSceneChangeValueSlot);
        memcpy(&sceneChange, &bits, sizeof(sceneChange));
        changeHistory = SceneChangeSlot(render::OpticalFlowSceneChangeHistorySlot) &
                        render::OpticalFlowSceneChangeHistoryMask;
        // 부정형 비교라 NaN도 걸린다.
        OpticalFlowCheck(sceneChange >= 0.0f && sceneChange <= 1.0f,
                         "the scene change value is between zero and one");
        OpticalFlowCheck(SceneChangeSlot(FinishedGroupSlot) == 0,
                         "the last group clears the finished group count");
    }

    void CheckSame() const noexcept {
        const IntVec2 size = flow.Size();
        bool same = size == forcedFlow.Size();
        for (int32 y = 0; same && y < size.y; ++y) {
            for (int32 x = 0; same && x < size.x; ++x) {
                same = flow.At(x, y, 0) == forcedFlow.At(x, y, 0) &&
                       flow.At(x, y, 1) == forcedFlow.At(x, y, 1);
            }
        }

        OpticalFlowCheck(same, "the wave and groupshared searches give the same motion");
    }

    void RetireReleased() noexcept {
        retired_.Clear();
        history_.TakeRetiredHandles(retired_);
        forcedHistory_.TakeRetiredHandles(retired_);
        for (const render::RenderHandle handle : retired_) {
            session_.Retire(handle);
        }
    }

    Allocator& allocator_;
    render::ShaderSet& shaders_;
    post_test::GraphSession session_;
    render::OpticalFlow engine_;
    render::OpticalFlow forced_;
    render::OpticalFlowHistory history_;
    render::OpticalFlowHistory forcedHistory_;
    Image color_;
    Image sceneChange_;
    Array<render::RenderHandle> retired_;
};

bool AllZero(const Image& flow) noexcept {
    const IntVec2 size = flow.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            if (flow.At(x, y, 0) != 0.0f || flow.At(x, y, 1) != 0.0f) {
                return false;
            }
        }
    }

    return true;
}

// 앞 프레임에서도 창 안이고 가장자리에서 한 블록 넘게 떨어진 블록 가운데 움직임이 정답인 몫이다.
double CorrectShare(const Image& flow, IntVec2 window, IntVec2 motion) noexcept {
    constexpr int32 Margin = 2 * BlockSize;
    const IntVec2 size = flow.Size();
    uint32 counted = 0;
    uint32 correct = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const IntVec2 block(x * BlockSize, y * BlockSize);
            const IntVec2 previous = block + motion;
            const bool inside = math::Min(block.x, previous.x) >= Margin &&
                                math::Min(block.y, previous.y) >= Margin &&
                                math::Max(block.x, previous.x) + BlockSize + Margin <= window.x &&
                                math::Max(block.y, previous.y) + BlockSize + Margin <= window.y;
            if (!inside) {
                continue;
            }

            ++counted;
            correct += flow.At(x, y, 0) == static_cast<float>(motion.x) &&
                               flow.At(x, y, 1) == static_cast<float>(motion.y)
                           ? 1u
                           : 0u;
        }
    }

    return counted == 0 ? 0.0 : static_cast<double>(correct) / static_cast<double>(counted);
}

// 한 걸음의 움직임(이번 → 앞, 픽셀)과 정답이어야 하는 블록의 최소 몫이다. 같은 그림에 FFX1의 식을
// 그대로 옮긴 CPU 계산은 160픽셀까지 0.999, 440픽셀에서 0.982다.
struct Step {
    IntVec2 motion;
    double minimumShare = 0.0;
};

constexpr Step Steps[] = {
    {IntVec2(0, 0), 1.0},     {IntVec2(3, -2), 0.99},      {IntVec2(-8, 8), 0.99},
    {IntVec2(21, 13), 0.99},  {IntVec2(-60, 44), 0.99},    {IntVec2(0, 0), 1.0},
    {IntVec2(160, 80), 0.99}, {IntVec2(-110, -159), 0.99},
};
constexpr IntVec2 FirstOffset(120, 100);

// 멈춘 그림으로 이력을 채운다. 그동안 움직임은 0이다.
bool WarmUp(Harness& harness, FrameDesc& frame, bool reset) noexcept {
    for (uint32 index = 0; index < render::OpticalFlowWarmupFrames; ++index) {
        frame.reset = reset && index == 0;
        if (!harness.Run(frame)) {
            return false;
        }

        OpticalFlowCheck(harness.frameIndex == index, "the frame index restarts at zero");
        OpticalFlowCheck(AllZero(harness.flow), "the warm-up frames have no motion");
        // 첫 프레임은 고른 히스토그램과 견주므로 판정이 그림에 달렸다. 그 뒤로는 멈춘 그림이다.
        if (index != 0) {
            OpticalFlowCheck(harness.sceneChange < StillSceneChange,
                             "a still image does not change the scene");
            OpticalFlowCheck((harness.changeHistory & 1u) == 0,
                             "a still image is not judged a scene change");
        }
    }

    frame.reset = false;
    return true;
}

bool RunStep(Harness& harness, FrameDesc& frame, const Step& step) noexcept {
    frame.offset = frame.offset + step.motion;
    if (!harness.Run(frame)) {
        return false;
    }

    const double share = CorrectShare(harness.flow, frame.size, step.motion);
    if (share < step.minimumShare) {
        printf("    optical flow motion (%d, %d): %.4f of the blocks are right\n", step.motion.x,
               step.motion.y, share);
    }

    OpticalFlowCheck(share >= step.minimumShare, "the interior blocks find the motion");
    OpticalFlowCheck(harness.changeHistory == 0, "a moving image is not judged a scene change");
    return true;
}

bool CheckMotion(Harness& harness, const Pattern& pattern) noexcept {
    FrameDesc frame;
    frame.pattern = &pattern;
    frame.offset = FirstOffset;
    if (!WarmUp(harness, frame, false)) {
        return false;
    }

    for (const Step& step : Steps) {
        if (!RunStep(harness, frame, step)) {
            return false;
        }
    }

    return true;
}

// 찾을 수 있는 가장 먼 거리(512픽셀)에 가까운 이동이다.
bool CheckLargeMotion(Harness& harness, const Pattern& pattern) noexcept {
    FrameDesc frame;
    frame.pattern = &pattern;
    frame.offset = IntVec2(0, 60);
    frame.size = LargeWindowSize;
    return WarmUp(harness, frame, false) && RunStep(harness, frame, Step{IntVec2(440, 0), 0.95}) &&
           RunStep(harness, frame, Step{IntVec2(-440, 0), 0.95});
}

// 다른 그림으로 바뀌면 네 프레임 동안 움직임이 0이고, 그 뒤 다시 따라간다.
bool CheckSceneChange(Harness& harness, const Pattern& pattern) noexcept {
    FrameDesc frame;
    frame.pattern = &pattern;
    frame.offset = FirstOffset;
    constexpr Step Move{IntVec2(5, 4), 0.98};
    for (uint32 index = 0; index < SceneChangeFrames; ++index) {
        if (!harness.Run(frame)) {
            return false;
        }

        OpticalFlowCheck(AllZero(harness.flow), "a scene change has no motion for four frames");
        OpticalFlowCheck(harness.changeHistory == 1u << index,
                         "only the cut frame is judged a scene change");
        if (index == 0) {
            OpticalFlowCheck(harness.sceneChange > CutSceneChange,
                             "the cut frame has a high scene change value");
        }

        // 같은 장면 안에서 움직여도 네 프레임은 0이다.
        frame.offset = frame.offset + Move.motion;
    }

    frame.offset = frame.offset - Move.motion;
    return RunStep(harness, frame, Move);
}

// 다시 시작하면 처음 프레임과 같다.
bool CheckReset(Harness& harness, const Pattern& pattern) noexcept {
    FrameDesc frame;
    frame.pattern = &pattern;
    frame.offset = FirstOffset;
    return WarmUp(harness, frame, true) && RunStep(harness, frame, Step{IntVec2(-4, 6), 0.98});
}

// scRGB로 바뀌면 이력이 다시 시작한다. 휘도 범위가 (0, 80)이라 그림의 값이 그대로 휘도다.
bool CheckScRgb(Harness& harness, const Pattern& pattern) noexcept {
    FrameDesc frame;
    frame.pattern = &pattern;
    frame.offset = FirstOffset;
    frame.transferFunction = render::OpticalFlowTransferScRgb;
    return WarmUp(harness, frame, false) && RunStep(harness, frame, Step{IntVec2(7, -3), 0.98});
}

// 휘도 범위의 최소보다 어두운 색은 최소와 같은 luma다. 음수가 정수로 바뀌면서 흰색이 되면 장면이
// 바뀐 것으로 보인다.
bool CheckScRgbBlack(Harness& harness, const Pattern& floor, const Pattern& black,
                     Vec2 luminance) noexcept {
    FrameDesc frame;
    frame.size = IntVec2(render::OpticalFlowMinimumSize, render::OpticalFlowMinimumSize);
    frame.transferFunction = render::OpticalFlowTransferScRgb;
    frame.luminance = luminance;
    for (uint32 index = 0; index < render::OpticalFlowWarmupFrames; ++index) {
        frame.pattern = index < render::OpticalFlowWarmupFrames / 2 ? &floor : &black;
        frame.reset = index == 0;
        if (!harness.Run(frame)) {
            return false;
        }

        OpticalFlowCheck(index == 0 || harness.sceneChange < StillSceneChange,
                         "a color below the minimum luminance is as dark as the minimum");
    }

    return true;
}

// 가장 작은 창과 홀수 크기다. 크기가 바뀌면 이력이 다시 시작한다.
bool CheckSizes(Harness& harness, const Pattern& pattern) noexcept {
    const IntVec2 sizes[] = {
        IntVec2(render::OpticalFlowMinimumSize, render::OpticalFlowMinimumSize), IntVec2(333, 201)};
    for (const IntVec2& size : sizes) {
        FrameDesc frame;
        frame.pattern = &pattern;
        frame.offset = FirstOffset;
        frame.size = size;
        if (!WarmUp(harness, frame, false) || !RunStep(harness, frame, Step{IntVec2(2, 1), 0.90})) {
            return false;
        }
    }

    return true;
}

} // namespace

uint32 RunOpticalFlowChecks(const char* name, graphics::Device& device,
                            Allocator& allocator) noexcept {
    opticalFlowFailures = 0;
    opticalFlowBackend = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        OpticalFlowCheck(false, "the active engine shader set is ready");
        return opticalFlowFailures;
    }

    if (!render::OpticalFlow::IsSupported(device.Caps(), *set)) {
        // D3D11과 OpenGL ES는 프레임 생성을 받지 않는다(55.3절 D12). 다른 장치는 받아야 한다.
        const graphics::Backend backend = device.Info().backend;
        OpticalFlowCheck(backend == graphics::Backend::OpenGL ||
                             backend == graphics::Backend::D3D11,
                         "the device supports optical flow");
        printf("  [SKIP] %s: optical flow is not supported\n", name);
        return opticalFlowFailures;
    }

    // 두 그림은 밝기 범위가 달라 히스토그램이 다르다.
    Pattern dark(allocator);
    Pattern bright(allocator);
    if (!dark.Build(1, LargeWindowSize, 0.0f, 0.4f) || !bright.Build(101, WindowSize, 0.5f, 0.5f)) {
        OpticalFlowCheck(false, "the test patterns are built");
        return opticalFlowFailures;
    }

    // 한 색으로 찬 두 그림이다: 휘도 범위의 최소와 0.
    constexpr Vec2 DarkLuminance(8.0f, ScRgbWhite);
    const IntVec2 smallWindow(render::OpticalFlowMinimumSize, render::OpticalFlowMinimumSize);
    Pattern floor(allocator);
    Pattern black(allocator);
    if (!floor.Build(1, smallWindow, DarkLuminance.x / ScRgbWhite, 0.0f) ||
        !black.Build(1, smallWindow, 0.0f, 0.0f)) {
        OpticalFlowCheck(false, "the flat test patterns are built");
        return opticalFlowFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        Harness harness(device, allocator, *set);
        // 앞 시험이 남긴 이력을 뒤 시험이 이어받는다: 장면 바뀜은 이동 뒤에, 다시 시작은 그 뒤에
        // 본다.
        const bool ran = CheckMotion(harness, dark) && CheckSceneChange(harness, bright) &&
                         CheckReset(harness, dark) && CheckScRgb(harness, bright) &&
                         CheckScRgbBlack(harness, floor, black, DarkLuminance) &&
                         CheckSizes(harness, dark) && CheckLargeMotion(harness, dark);
        OpticalFlowCheck(ran, "every frame runs");
        FrameDesc rejected;
        rejected.pattern = &dark;
        harness.CheckRejections(rejected);
    }

    OpticalFlowCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  [%s] %s optical flow\n", opticalFlowFailures == 0 ? "PASS" : "FAIL", name);
    return opticalFlowFailures;
}

} // namespace sandbox
