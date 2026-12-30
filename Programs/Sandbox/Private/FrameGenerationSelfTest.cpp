#include "FrameGenerationSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Platform/PlatformMath.h>
#include <Renderer/FrameGeneration.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using post_test::Image;
using render::FrameGenerationSkipReason;

uint32 generationFailures = 0;
const char* generationBackend = "";

void GenerationCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++generationFailures;
        printf("  [FAIL] %s: frame generation: %s\n", generationBackend, what);
    }
}

constexpr IntVec2 GenerationWindow(160, 96);
// 멈춘 장면의 색과, 생성한 색이 이것과 다를 수 있는 폭이다.
constexpr float StillColor[3] = {0.25f, 0.5f, 0.125f};
constexpr float StillTolerance = 1.0f / 255.0f;
constexpr float StillDepth = 0.05f;

// 멈춘 단색 장면을 그린 창이다.
class GenerationWindowBench {
public:
    GenerationWindowBench(graphics::Device& device, Allocator& allocator,
                          render::ShaderSet& shaders) noexcept
        : allocator_(allocator), shaders_(shaders), session_(device, allocator, &GenerationCheck),
          generation_(allocator), color_(allocator), depth_(allocator), generated_(allocator),
          view_(allocator), retired_(allocator) {
        view_.view.id.slot = SlotHandle{1, 1};
        view_.view.outputSize = GenerationWindow;
        view_.view.renderSize = GenerationWindow;
        view_.view.nearPlane = 10.0;
        view_.historyReset = false;
    }

    ~GenerationWindowBench() {
        generation_.Close();
        Retire();
    }

    bool Build() noexcept {
        if (!color_.Resize(GenerationWindow, true) || !depth_.Resize(GenerationWindow, false)) {
            return false;
        }

        for (int32 y = 0; y < GenerationWindow.y; ++y) {
            for (int32 x = 0; x < GenerationWindow.x; ++x) {
                for (uint32 channel = 0; channel < 3; ++channel) {
                    color_.Set(x, y, channel, StillColor[channel]);
                }

                color_.Set(x, y, 3, 1.0f);
                depth_.Set(x, y, 0, StillDepth);
            }
        }

        return true;
    }

    // 프레임 하나를 돌리고 이유가 expected인지, 생성했으면 색이 그대로인지 본다.
    void Expect(FrameGenerationSkipReason expected, const char* what) noexcept {
        reason_ = FrameGenerationSkipReason::Count;
        post_test::Captures captures;
        const bool executed = session_.Run(&GenerationWindowBench::AddFrame, this, captures);
        generation_.FinishFrame(executed && !failNext);
        failNext = false;
        Retire();
        GenerationCheck(executed && reason_ == expected, what);
        if (executed && reason_ == FrameGenerationSkipReason::None) {
            GenerationCheck(IsStill(), "a still scene keeps its color");
        }
    }

    // 프레임 하나를 돌린 뒤 창에 청할 표시 방식이다. 표시 queue가 없는 장치에서도 실패 규칙을 볼 수
    // 있게 그 능력만 있는 것으로 친다.
    graphics::SwapChainPresentMode PresentMode(graphics::DeviceCaps caps) noexcept {
        caps.features.pacedPresent = true;
        render::FrameGenerationSettings settings;
        settings.method = render::FrameGenerationMethod::Fsr;
        return generation_.SelectPresentMode(caps, shaders_, settings);
    }

    const render::FrameGenerationStatistics& Statistics() const noexcept {
        return generation_.Statistics();
    }

    // 다음 프레임의 조건이다.
    bool enabled = true;
    bool scene = true;
    bool cut = false;
    graphics::SwapChainColorSpace colorSpace = graphics::SwapChainColorSpace::Srgb;
    // 다음 프레임을 호스트가 실행하지 못한 것으로 알린다.
    bool failNext = false;

private:
    static bool AddFrame(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                         post_test::Captures& captures) noexcept {
        auto& self = *static_cast<GenerationWindowBench*>(user);
        render::RendererSceneOutput output{};
        render::FrameGenerationInputs inputs;
        if (!Upload(graph, self.allocator_, self.color_, "GenerationTestLayer",
                    inputs.sceneLayer) ||
            !Upload(graph, self.allocator_, self.depth_, "GenerationTestDepth", output.depth)) {
            return false;
        }

        output.view = self.view_.view.id;
        output.displayed = self.scene;
        self.view_.historyReset = self.cut;
        inputs.settings.method =
            self.enabled ? render::FrameGenerationMethod::Fsr : render::FrameGenerationMethod::None;
        inputs.presentMode = graphics::SwapChainPresentMode::Paced;
        inputs.windowSize = GenerationWindow;
        inputs.colorSpace = self.colorSpace;
        inputs.sceneOutputs = Span<const render::RendererSceneOutput>(&output, 1);
        inputs.views = Span<const render::RenderViewResult>(&self.view_, 1);
        inputs.engineShaders = &self.shaders_;
        auto result = self.generation_.AddPasses(graph, cache, inputs);
        if (!result) {
            return false;
        }

        self.reason_ = result.Value().reason;
        const bool generated = !result.Value().color.IsNull();
        GenerationCheck(generated == (self.reason_ == FrameGenerationSkipReason::None),
                        "only a generated frame has a picture");
        return !generated ||
               captures.Add(result.Value().color, self.generated_, GenerationWindow, true);
    }

    bool IsStill() const noexcept {
        for (int32 y = 0; y < GenerationWindow.y; ++y) {
            for (int32 x = 0; x < GenerationWindow.x; ++x) {
                for (uint32 channel = 0; channel < 3; ++channel) {
                    // 부정형 비교라 NaN도 걸린다.
                    const float difference = platform::PlatformMath::Abs(
                        generated_.At(x, y, channel) - StillColor[channel]);
                    if (!(difference <= StillTolerance)) {
                        return false;
                    }
                }
            }
        }

        return true;
    }

    void Retire() noexcept {
        retired_.Clear();
        generation_.TakeRetiredHandles(retired_);
        for (const render::RenderHandle handle : retired_) {
            session_.Retire(handle);
        }
    }

    Allocator& allocator_;
    render::ShaderSet& shaders_;
    post_test::GraphSession session_;
    render::FrameGeneration generation_;
    Image color_;
    Image depth_;
    Image generated_;
    render::RenderViewResult view_;
    Array<render::RenderHandle> retired_;
    FrameGenerationSkipReason reason_ = FrameGenerationSkipReason::Count;
};

// 생성한 프레임만 실패하면, 이력을 다시 쌓는 프레임이 사이마다 성공해도 멈춘다. 생성에 성공한
// 프레임은 센 것을 지운다.
void CheckRepeatedFailures(GenerationWindowBench& window,
                           const graphics::DeviceCaps& caps) noexcept {
    using graphics::SwapChainPresentMode;
    constexpr uint32 Limit = render::FrameGeneration::FailureLimit;
    const auto failGenerated = [&window]() noexcept {
        window.Expect(FrameGenerationSkipReason::NoHistory, "the history restarts by itself");
        window.failNext = true;
        window.Expect(FrameGenerationSkipReason::None, "the dropped frame was generated");
    };
    GenerationCheck(window.PresentMode(caps) == SwapChainPresentMode::Paced,
                    "a new window uses paced presentation");
    for (uint32 index = 1; index < Limit; ++index) {
        failGenerated();
    }

    window.Expect(FrameGenerationSkipReason::NoHistory, "the history restarts before a success");
    window.Expect(FrameGenerationSkipReason::None, "a generated frame clears the failures");
    window.scene = false;
    window.Expect(FrameGenerationSkipReason::NoScene, "the history is dropped on purpose");
    window.scene = true;
    for (uint32 index = 0; index < Limit; ++index) {
        GenerationCheck(window.PresentMode(caps) == SwapChainPresentMode::Paced,
                        "fewer failures than the limit keep paced presentation");
        failGenerated();
    }

    GenerationCheck(window.PresentMode(caps) == SwapChainPresentMode::Direct,
                    "repeated failures of generated frames fall back to direct presentation");
}

} // namespace

uint32 RunFrameGenerationChecks(const char* name, graphics::Device& device,
                                Allocator& allocator) noexcept {
    generationFailures = 0;
    generationBackend = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        GenerationCheck(false, "the active engine shader set is ready");
        return generationFailures;
    }

    if (!render::FrameInterpolation::IsSupported(device.Caps(), *set)) {
        // 받아야 하는 장치인지는 RunFrameInterpolationChecks가 본다.
        printf("  [SKIP] %s: frame generation is not supported\n", name);
        return generationFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        GenerationWindowBench window(device, allocator, *set);
        if (!window.Build()) {
            GenerationCheck(false, "the test scene is built");
            return generationFailures;
        }

        window.Expect(FrameGenerationSkipReason::NoHistory, "the first frame has no history");
        window.Expect(FrameGenerationSkipReason::None, "the second frame generates");
        window.cut = true;
        window.Expect(FrameGenerationSkipReason::HistoryReset, "a camera cut restarts");
        window.cut = false;
        window.Expect(FrameGenerationSkipReason::None, "the cut frame starts a new history");

        window.failNext = true;
        window.Expect(FrameGenerationSkipReason::None, "the dropped frame had a history");
        window.Expect(FrameGenerationSkipReason::NoHistory, "a dropped frame loses the history");
        window.Expect(FrameGenerationSkipReason::None, "the history comes back after a drop");

        window.scene = false;
        window.Expect(FrameGenerationSkipReason::NoScene, "a window without a scene is skipped");
        window.scene = true;
        window.Expect(FrameGenerationSkipReason::NoHistory, "a returning scene restarts");
        window.Expect(FrameGenerationSkipReason::None, "a returned scene generates");

        window.enabled = false;
        window.Expect(FrameGenerationSkipReason::Disabled, "a disabled frame is skipped");
        window.enabled = true;
        window.Expect(FrameGenerationSkipReason::NoHistory, "enabling restarts");
        window.Expect(FrameGenerationSkipReason::None, "an enabled window generates");

        window.colorSpace = graphics::SwapChainColorSpace::Hdr10;
        window.Expect(FrameGenerationSkipReason::NoHistory, "a new color space restarts");
        window.Expect(FrameGenerationSkipReason::None, "an HDR window generates");
        window.colorSpace = graphics::SwapChainColorSpace::ScRgb;
        window.Expect(FrameGenerationSkipReason::None, "both HDR color spaces share a history");

        const render::FrameGenerationStatistics& statistics = window.Statistics();
        const auto skipped = [&statistics](FrameGenerationSkipReason reason) noexcept {
            return statistics.skipped[static_cast<usize>(reason)];
        };
        GenerationCheck(statistics.generated == 8 &&
                            skipped(FrameGenerationSkipReason::NoHistory) == 5 &&
                            skipped(FrameGenerationSkipReason::HistoryReset) == 1 &&
                            skipped(FrameGenerationSkipReason::NoScene) == 1 &&
                            skipped(FrameGenerationSkipReason::Disabled) == 0,
                        "the statistics count every frame once");
    }

    {
        GenerationWindowBench window(device, allocator, *set);
        if (window.Build()) {
            CheckRepeatedFailures(window, device.Caps());
        } else {
            GenerationCheck(false, "the failure test scene is built");
        }
    }

    GenerationCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  [%s] %s frame generation\n", generationFailures == 0 ? "PASS" : "FAIL", name);
    return generationFailures;
}

} // namespace sandbox
