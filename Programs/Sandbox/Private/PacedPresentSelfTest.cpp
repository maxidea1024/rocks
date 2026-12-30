#include "PacedPresentSelfTest.h"

#include "SelfTestEnvironment.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/PacedFrameGate.h>
#include <Platform/Clock.h>
#include <PlatformWindow/Window.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 PacedWindowSize = 64;
constexpr uint32 PacedResizedSize = 48;
// 간격 평균(10개)이 차고도 몇 프레임을 더 내보낸다.
constexpr uint32 PacedFrames = 16;
constexpr uint32 PacedFramesAlone = 4;
constexpr uint32 PacedFramesAfterChange = 4;
// 화면이 표시를 받지 않을 때 표시 스레드가 그림마다 기다리는 1초보다 길다.
constexpr uint32 PacedGateTimeoutMs = 10'000;

uint32 pacedFailures = 0;
const char* pacedBackendName = "";

void CheckPaced(bool condition, const char* what) noexcept {
    if (!condition) {
        ++pacedFailures;
        printf("  [FAIL] %s paced present: %s\n", pacedBackendName, what);
    }
}

template <class T>
bool FailsWith(const Result<T>& result, ErrorCode code) noexcept {
    return !result && result.Error() == code;
}

// 두 장을 서로 다른 색으로 지우고 마지막 제출의 지점을 돌려준다.
Result<GpuFencePoint> DrawPair(Device& device, const PacedFrame& pair, uint32 frame) noexcept {
    // 8 bit로 정확히 남는 값이다.
    const float shade = static_cast<float>(frame % 256) / 255.0f;
    auto generated = device.BeginOffscreen(pair.generated, {shade, 0.0f, 1.0f, 1.0f});
    if (!generated) {
        return Result<GpuFencePoint>::Failure(generated.Error());
    }

    auto first = device.EndFrame();
    if (!first) {
        return first;
    }

    auto rendered = device.BeginOffscreen(pair.rendered, {shade, 1.0f, 0.0f, 1.0f});
    if (!rendered) {
        return Result<GpuFencePoint>::Failure(rendered.Error());
    }

    return device.EndFrame();
}

// 프레임 count개를 빌려 그리고 내보낸다. gate가 있으면 프레임마다 게임 lane처럼 입력 앞에서
// 기다린다.
bool PresentFrames(Device& device, SwapChainHandle swapChain, uint32 count, bool hasGenerated,
                   PacedFrameGate* gate = nullptr) noexcept {
    for (uint32 frame = 0; frame < count; ++frame) {
        PacedFrameTicket ticket;
        if (gate != nullptr) {
            if (!gate->Wait(PacedGateTimeoutMs)) {
                printf("    frame %u: the frame gate did not open\n", frame);
                return false;
            }

            ticket = gate->Begin();
        }

        const uint64 inputTime = platform::MonotonicNanoseconds();
        auto pair = device.AcquirePacedFrame(swapChain);
        if (!pair) {
            printf("    frame %u: acquire failed (%s)\n", frame, ErrorCodeName(pair.Error()));
            return false;
        }

        auto drawn = DrawPair(device, pair.Value(), frame);
        if (!drawn) {
            printf("    frame %u: drawing failed (%s)\n", frame, ErrorCodeName(drawn.Error()));
            return false;
        }

        PacedPresentDesc desc;
        desc.ready = drawn.Value();
        desc.hasGenerated = hasGenerated;
        desc.inputTime = inputTime;
        desc.gate = ticket.Gate();
        if (auto presented = device.PresentPaced(swapChain, desc); !presented) {
            printf("    frame %u: present failed (%s)\n", frame, ErrorCodeName(presented.Error()));
            return false;
        }

        (void)ticket.Detach();
    }

    return true;
}

// 텍스처의 첫 픽셀이 (shade, green, blue)인가다(RGBA8Unorm).
bool FirstPixelIs(Device& device, Allocator& allocator, TextureHandle texture, uint32 size,
                  uint8 shade, uint8 green, uint8 blue) noexcept {
    Array<uint8> bytes(allocator);
    if (!bytes.TryResize(static_cast<usize>(size) * size * 4) ||
        !device.ReadPixels(texture, bytes.View())) {
        return false;
    }

    const bool same = bytes[0] == shade && bytes[1] == green && bytes[2] == blue;
    if (!same) {
        printf("    pixel is (%u, %u, %u), expected (%u, %u, %u)\n", bytes[0], bytes[1], bytes[2],
               shade, green, blue);
    }

    return same;
}

void CheckCallOrder(Device& device, SwapChainHandle swapChain) noexcept {
    PacedPresentDesc desc;
    CheckPaced(FailsWith(device.BeginFrame(swapChain, {}), ErrorCode::InvalidArgument),
               "BeginFrame is rejected");
    CheckPaced(FailsWith(device.PresentPaced(swapChain, desc), ErrorCode::InvalidArgument) &&
                   FailsWith(device.ReleasePacedFrame(swapChain), ErrorCode::InvalidArgument),
               "presenting or releasing without a pair is rejected");
    auto pair = device.AcquirePacedFrame(swapChain);
    CheckPaced(pair.IsOk(), "acquire");
    if (!pair) {
        return;
    }

    CheckPaced(
        FailsWith(device.AcquirePacedFrame(swapChain), ErrorCode::Busy) &&
            FailsWith(device.ResizeSwapChain(swapChain, PacedResizedSize, PacedResizedSize),
                      ErrorCode::Busy) &&
            FailsWith(device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::ScRgb),
                      ErrorCode::Busy) &&
            FailsWith(device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Direct),
                      ErrorCode::Busy),
        "nothing is rebuilt while a pair is acquired");
    CheckPaced(FailsWith(device.PresentPaced(swapChain, desc), ErrorCode::InvalidArgument),
               "a null fence point is rejected");
    auto recording = device.BeginOffscreen(pair.Value().rendered, {});
    CheckPaced(recording.IsOk() && FailsWith(device.PresentPaced(swapChain, desc), ErrorCode::Busy),
               "presenting while recording is rejected");
    if (recording) {
        CheckPaced(device.EndFrame().IsOk(), "ending the recording");
    }

    CheckPaced(device.ReleasePacedFrame(swapChain).IsOk(), "a failed frame returns its pair");
}

// 크기를 바꾸면 넘긴 프레임이 모두 나간 뒤 돌아온다. 그래서 그 뒤의 수가 정확하다.
void CheckCountsAndResize(Device& device, Allocator& allocator,
                          SwapChainHandle swapChain) noexcept {
    PacedFrameGate gate;
    CheckPaced(PresentFrames(device, swapChain, PacedFrames, true, &gate),
               "frames with a generated one");
    CheckPaced(PresentFrames(device, swapChain, PacedFramesAlone, false),
               "frames without a generated one");
    // 쌍은 번갈아 쓴다. 지금 빌리는 것은 끝에서 둘째 프레임의 쌍이고, 표시가 끝나 돌아온 것이다.
    auto pair = device.AcquirePacedFrame(swapChain);
    CheckPaced(pair.IsOk(), "acquire after the frames");
    if (!pair) {
        return;
    }

    constexpr uint8 Shade = PacedFramesAlone - 2;
    CheckPaced(
        FirstPixelIs(device, allocator, pair.Value().generated, PacedWindowSize, Shade, 0, 255) &&
            FirstPixelIs(device, allocator, pair.Value().rendered, PacedWindowSize, Shade, 255, 0),
        "the display textures keep their contents and state");
    CheckPaced(device.ReleasePacedFrame(swapChain).IsOk(), "release");
    CheckPaced(device.ResizeSwapChain(swapChain, PacedResizedSize, PacedResizedSize).IsOk(),
               "resize");
    CheckPaced(
        FailsWith(device.GetTextureSubresources(pair.Value().rendered), ErrorCode::StaleHandle),
        "a resize replaces the display textures");
    CheckPaced(gate.Outstanding() == 0, "every shown frame returned its ticket");
    auto statistics = device.GetPresentStatistics(swapChain);
    CheckPaced(statistics && statistics.Value().generatedPresents == PacedFrames &&
                   statistics.Value().renderedPresents == PacedFrames + PacedFramesAlone &&
                   statistics.Value().inputToPresent > 0,
               "every submitted image was presented once");
    if (statistics) {
        printf(
            "  %s paced present: last pacing error %.3f ms, input to present %.3f ms, to display "
            "%.3f ms\n",
            pacedBackendName, static_cast<double>(statistics.Value().pacingError) / 1.0e6,
            static_cast<double>(statistics.Value().inputToPresent) / 1.0e6,
            static_cast<double>(statistics.Value().inputToDisplay) / 1.0e6);
    }

    auto resized = device.AcquirePacedFrame(swapChain);
    CheckPaced(resized.IsOk(), "acquire after the resize");
    if (resized) {
        auto size = device.GetTextureSubresources(resized.Value().generated);
        CheckPaced(size && size.Value().width == PacedResizedSize &&
                       size.Value().height == PacedResizedSize,
                   "the display textures have the new size");
        CheckPaced(device.ReleasePacedFrame(swapChain).IsOk(), "release after the resize");
    }

    CheckPaced(PresentFrames(device, swapChain, PacedFramesAfterChange, true),
               "frames after the resize");
}

// 내보낸 차례대로 백버퍼를 갈무리해 생성 프레임, 그린 프레임 순서와 그림을 본다.
void CheckPresentedImages(Device& device, Allocator& allocator,
                          SwapChainHandle swapChain) noexcept {
    TextureDesc desc;
    desc.width = PacedResizedSize;
    desc.height = PacedResizedSize;
    desc.format = SwapChainBufferFormat(SwapChainColorSpace::Srgb);
    desc.usage = TextureUsage::RenderTarget;
    auto first = device.CreateTexture(desc, {});
    auto second = device.CreateTexture(desc, {});
    desc.width = PacedResizedSize * 2;
    auto wrong = device.CreateTexture(desc, {});
    CheckPaced(first && second && wrong, "capture textures");
    if (!first || !second || !wrong) {
        return;
    }

    constexpr uint32 Shade = 77;
    for (const bool hasGenerated : {true, false}) {
        auto pair = device.AcquirePacedFrame(swapChain);
        auto drawn = pair ? DrawPair(device, pair.Value(), Shade)
                          : Result<GpuFencePoint>::Failure(pair.Error());
        CheckPaced(drawn.IsOk(), "drawing a captured frame");
        if (!drawn) {
            break;
        }

        PacedPresentDesc present;
        present.ready = drawn.Value();
        present.hasGenerated = hasGenerated;
        present.captures[0] = wrong.Value();
        CheckPaced(FailsWith(device.PresentPaced(swapChain, present), ErrorCode::InvalidArgument),
                   "a capture of another size is rejected");
        present.captures[0] = first.Value();
        present.captures[1] = hasGenerated ? second.Value() : TextureHandle{};
        CheckPaced(device.PresentPaced(swapChain, present).IsOk(), "presenting a captured frame");
        // 다시 만들면 표시가 끝난 뒤 돌아온다.
        CheckPaced(device.ResizeSwapChain(swapChain, PacedResizedSize, PacedResizedSize).IsOk(),
                   "finishing the captured frame");
        if (hasGenerated) {
            CheckPaced(
                FirstPixelIs(device, allocator, first.Value(), PacedResizedSize, Shade, 0, 255) &&
                    FirstPixelIs(device, allocator, second.Value(), PacedResizedSize, Shade, 255,
                                 0),
                "the generated image is shown first and the rendered one second");
        } else {
            CheckPaced(
                FirstPixelIs(device, allocator, first.Value(), PacedResizedSize, Shade, 255, 0),
                "only the rendered image is shown");
        }
    }

    for (const TextureHandle texture : {first.Value(), second.Value(), wrong.Value()}) {
        device.Retire(texture);
    }
}

void CheckPacedColorSpaces(Device& device, SwapChainHandle swapChain) noexcept {
    for (const SwapChainColorSpace colorSpace :
         {SwapChainColorSpace::Hdr10, SwapChainColorSpace::ScRgb, SwapChainColorSpace::Srgb}) {
        auto changed = device.SetSwapChainColorSpace(swapChain, colorSpace);
        CheckPaced(changed.IsOk() || changed.Error() == ErrorCode::Unsupported, "color space");
        // 받지 않은 색 공간이면 앞의 색 공간으로 이어진다.
        CheckPaced(PresentFrames(device, swapChain, PacedFramesAfterChange, true),
                   "frames after a color space change");
    }
}

// 끈 쪽도 같은 자로 잰다. 알린 입력 시각은 present 하나에만 쓴다.
void CheckDirectInputTime(Device& device, SwapChainHandle swapChain) noexcept {
    for (const bool hasInput : {true, false}) {
        if (hasInput) {
            CheckPaced(
                device.SetPresentInputTime(swapChain, platform::MonotonicNanoseconds()).IsOk(),
                "setting the input time of a direct frame");
        }

        CheckPaced(device.BeginFrame(swapChain, {}).IsOk() && device.EndFrame().IsOk(),
                   "a direct frame with an input time");
        auto statistics = device.GetPresentStatistics(swapChain);
        CheckPaced(statistics && (statistics.Value().inputToPresent > 0) == hasInput &&
                       statistics.Value().renderedPresents ==
                           PacedFramesAfterChange + (hasInput ? 1u : 2u) &&
                       statistics.Value().generatedPresents == 0,
                   "the direct present statistics");
    }
}

void CheckModeSwitches(Device& device, SwapChainHandle swapChain) noexcept {
    constexpr uint32 Switches = 3;
    for (uint32 index = 0; index < Switches; ++index) {
        CheckPaced(device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Direct).IsOk(),
                   "switch to direct");
        CheckPaced(FailsWith(device.AcquirePacedFrame(swapChain), ErrorCode::InvalidArgument),
                   "a direct swap chain has no pairs");
        for (uint32 frame = 0; frame < PacedFramesAfterChange; ++frame) {
            CheckPaced(device.BeginFrame(swapChain, {0.0f, 0.5f, 0.0f, 1.0f}).IsOk() &&
                           device.EndFrame().IsOk(),
                       "a direct frame after the switch");
        }

        CheckDirectInputTime(device, swapChain);

        CheckPaced(device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Paced).IsOk(),
                   "switch to paced");
        auto statistics = device.GetPresentStatistics(swapChain);
        CheckPaced(statistics && statistics.Value().renderedPresents == 0,
                   "a switch clears the statistics");
        CheckPaced(FailsWith(device.SetPresentInputTime(swapChain, 1), ErrorCode::InvalidArgument),
                   "a paced swap chain takes its input time with the frame");
        CheckPaced(PresentFrames(device, swapChain, PacedFramesAfterChange, true),
                   "a paced frame after the switch");
    }
}

SwapChainDesc PacedSwapChainDesc(platform::Window& window, bool vsync) noexcept {
    const platform::NativeWindowHandle native = window.NativeHandle();
    SwapChainDesc desc;
    desc.surface.window = native.window;
    desc.surface.instance = native.instance;
    desc.width = PacedWindowSize;
    desc.height = PacedWindowSize;
    desc.vsync = vsync;
    return desc;
}

Result<UniquePtr<platform::Window>> CreatePacedWindow(Allocator& allocator) noexcept {
    platform::WindowDesc desc;
    desc.title = "Rocks paced present self-test";
    desc.width = PacedWindowSize;
    desc.height = PacedWindowSize;
    desc.resizable = false;
    desc.visible = false;
    return platform::Window::Create(allocator, desc);
}

// 화면 갱신을 기다리는 표시다. 프레임이 남은 채 놓아도 모두 끝난 뒤 돌아온다.
void CheckVsyncAndRetire(Device& device, platform::Window& window) noexcept {
    auto created = device.CreateSwapChain(PacedSwapChainDesc(window, true));
    CheckPaced(created.IsOk(), "a swap chain on the same window after the retired one");
    if (!created) {
        return;
    }

    const SwapChainHandle swapChain = created.Value();
    CheckPaced(device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Paced).IsOk() &&
                   PresentFrames(device, swapChain, PacedFramesAfterChange, true),
               "frames with vertical sync");
    device.Retire(swapChain);
    CheckPaced(FailsWith(device.AcquirePacedFrame(swapChain), ErrorCode::StaleHandle),
               "a retired swap chain is stale");
    CheckPaced(device.WaitIdle().IsOk(), "wait idle");
}

} // namespace

uint32 RunPacedPresentChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    pacedFailures = 0;
    pacedBackendName = name;
    if (!device.Caps().features.pacedPresent) {
        CheckPaced(FailsWith(device.SetSwapChainPresentMode({}, SwapChainPresentMode::Paced),
                             ErrorCode::Unsupported) &&
                       FailsWith(device.AcquirePacedFrame({}), ErrorCode::Unsupported),
                   "a device without paced present reports it as unsupported");
        return pacedFailures;
    }

    if (const char* reason = WindowPresentUnavailableReason(device)) {
        printf("  [NOT RUN] %s paced present (%s)\n", name, reason);
        return pacedFailures;
    }

    auto window = CreatePacedWindow(allocator);
    if (!window) {
        printf("  [NOT RUN] %s paced present (window unavailable)\n", name);
        return pacedFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    auto created = device.CreateSwapChain(PacedSwapChainDesc(*window.Value(), false));
    CheckPaced(created.IsOk(), "swap chain creation");
    if (!created) {
        return pacedFailures;
    }

    const SwapChainHandle swapChain = created.Value();
    CheckPaced(
        FailsWith(device.SetSwapChainPresentMode(swapChain, static_cast<SwapChainPresentMode>(200)),
                  ErrorCode::InvalidArgument) &&
            device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Direct).IsOk(),
        "an unknown mode is rejected and the current one is accepted");
    const bool paced =
        device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Paced).IsOk();
    CheckPaced(paced, "switch to paced");
    if (paced) {
        CheckCallOrder(device, swapChain);
        CheckCountsAndResize(device, allocator, swapChain);
        CheckPresentedImages(device, allocator, swapChain);
        CheckPacedColorSpaces(device, swapChain);
        window.Value()->Minimize();
        CheckPaced(PresentFrames(device, swapChain, PacedFramesAfterChange, true),
                   "frames of a minimized window");
        CheckModeSwitches(device, swapChain);
    }

    device.Retire(swapChain);
    CheckPaced(device.WaitIdle().IsOk(), "wait idle after the retire");
    CheckVsyncAndRetire(device, *window.Value());
    const uint64 validationErrors = device.ValidationErrorCount() - validationBefore;
    CheckPaced(validationErrors == 0, "validation errors are zero");
    return pacedFailures;
}

uint32 RunPacedPresentShutdownChecks(const char* name, UniquePtr<Device> device,
                                     Allocator& allocator) noexcept {
    pacedFailures = 0;
    pacedBackendName = name;
    auto window = CreatePacedWindow(allocator);
    if (!window) {
        printf("  [NOT RUN] %s paced present shutdown (window unavailable)\n", name);
        return pacedFailures;
    }

    auto created = device->CreateSwapChain(PacedSwapChainDesc(*window.Value(), false));
    CheckPaced(
        created &&
            device->SetSwapChainPresentMode(created.Value(), SwapChainPresentMode::Paced).IsOk() &&
            PresentFrames(*device, created.Value(), 2, true),
        "frames before the device closes");
    // 스왑체인을 놓지 않고 닫는다. 창은 장치보다 오래 산다.
    device.Reset();
    return pacedFailures;
}

} // namespace sandbox
