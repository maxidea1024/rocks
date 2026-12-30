#include "NativeInteropSelfTest.h"

#include <Core/Containers/Array.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/NativeInterop.h>
#include <Platform/Memory.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 TextureSize = 8;
// RGBA8Unorm의 native 형식 값이다(DXGI_FORMAT_R8G8B8A8_UNORM·VK_FORMAT_R8G8B8A8_UNORM·
// MTLPixelFormatRGBA8Unorm — native
// 헤더 없이 비교한다).
constexpr uint32 DxgiRgba8Unorm = 28;
constexpr uint32 VulkanRgba8Unorm = 37;
constexpr uint32 MetalRgba8Unorm = 70;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s native interop: %s\n", backendName, what);
    }
}

NativeApi ExpectedApi(Backend backend) noexcept {
    switch (backend) {
    case Backend::D3D11:
        return NativeApi::D3D11;
    case Backend::D3D12:
        return NativeApi::D3D12;
    case Backend::Vulkan:
        return NativeApi::Vulkan;
    case Backend::Metal:
        return NativeApi::Metal;
    case Backend::OpenGL:
        break;
    }

    return NativeApi::None;
}

// nativeInterop이 없는 장치: 장치·기록 호출이 모두 Unsupported다.
void RunUnsupported(Device& device) noexcept {
    Check(device.GetNativeDevice().Error() == ErrorCode::Unsupported,
          "GetNativeDevice is unsupported without nativeInterop");
    auto frame = device.BeginPass(PassDesc{});
    Check(frame.IsOk(), "a pass without attachments begins");
    if (frame) {
        Check(frame.Value()->BeginNativeCommands().Error() == ErrorCode::Unsupported,
              "BeginNativeCommands is unsupported without nativeInterop");
    }

    Check(frame && device.EndFrame(), "the pass ends");
}

void RunSupported(Device& device, Allocator& allocator, NativeApi api) noexcept {
    auto native = device.GetNativeDevice();
    Check(native.IsOk(), "GetNativeDevice succeeds");
    if (!native) {
        return;
    }

    const NativeDevice& handles = native.Value();
    Check(handles.api == api && handles.device != nullptr && handles.queue != nullptr,
          "the native device carries the API, device and queue");
    if (api == NativeApi::Vulkan) {
        Check(handles.instance != nullptr && handles.physicalDevice != nullptr &&
                  handles.getInstanceProcAddr != nullptr && handles.getDeviceProcAddr != nullptr,
              "the Vulkan native device carries the instance, physical device and loaders");
    }

    Array<uint8> image(allocator);
    Check(image.TryResize(static_cast<usize>(TextureSize) * TextureSize * 4).IsOk(),
          "image memory");
    for (usize index = 0; index < image.Size(); ++index) {
        image[index] = static_cast<uint8>(index * 7 + 3);
    }

    TextureDesc desc;
    desc.width = TextureSize;
    desc.height = TextureSize;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.usage = TextureUsage::Sampled;
    auto source = device.CreateTexture(desc, image.View());
    platform::MemorySet(image.Data(), 0, image.Size());
    auto destination = device.CreateTexture(desc, image.View());
    Check(source && destination, "copy textures");
    if (!source || !destination) {
        return;
    }

    auto frame = device.BeginPass(PassDesc{});
    Check(frame.IsOk(), "a pass without attachments begins");
    if (frame) {
        CommandContext& commands = *frame.Value();
        auto texture = commands.GetNativeTexture(source.Value());
        const uint32 format = api == NativeApi::Vulkan  ? VulkanRgba8Unorm
                              : api == NativeApi::Metal ? MetalRgba8Unorm
                                                        : DxgiRgba8Unorm;
        Check(texture.IsOk() && texture.Value().resource != nullptr &&
                  texture.Value().format == format && texture.Value().width == TextureSize &&
                  texture.Value().height == TextureSize && texture.Value().mipCount == 1 &&
                  texture.Value().sliceCount == 1,
              "GetNativeTexture gives the resource, format and size");
        Check((api != NativeApi::Vulkan && api != NativeApi::Metal) ||
                  (texture && texture.Value().view != nullptr),
              "the Vulkan or Metal native texture carries its view");
        Check(commands.GetNativeTexture(TextureHandle{}).Error() == ErrorCode::InvalidArgument,
              "GetNativeTexture rejects a null handle");
        auto opened = commands.BeginNativeCommands();
        Check(opened.IsOk() && opened.Value().api == api && opened.Value().commands != nullptr,
              "BeginNativeCommands gives the native command list");
        Check(commands.BeginNativeCommands().Error() == ErrorCode::WrongContext,
              "a second BeginNativeCommands is WrongContext");
        commands.EndNativeCommands();
        // 상태 캐시를 무효로 한 뒤에도 기록이 이어진다(D3D11은 앞 기록을 먼저 실행했다).
        Check(commands.CopyTexture(destination.Value(), source.Value()).IsOk(),
              "a copy records after EndNativeCommands");
    }

    Check(frame && device.EndFrame(), "the pass ends");
    Array<uint8> pixels(allocator);
    bool copied = pixels.TryResize(image.Size()).IsOk() &&
                  device.ReadTexture(destination.Value(), 0, 0, pixels.View()).IsOk();
    for (usize index = 0; copied && index < pixels.Size(); ++index) {
        copied = pixels[index] == static_cast<uint8>(index * 7 + 3);
    }

    Check(copied, "the copy after the native recording carries the bytes");

    // attachment가 묶인 pass 안에서도 열고 닫을 수 있고 pass가 끝난다(Renderer 50.7절 개정 517 —
    // 그래프는 compute pass를 앞 raster 기록에 이어 쓴다).
    TextureDesc targetDesc = desc;
    targetDesc.usage = TextureUsage::RenderTarget;
    auto target = device.CreateTexture(targetDesc, {});
    Check(target.IsOk(), "render target");
    if (target) {
        auto pass = device.BeginOffscreen(target.Value(), {});
        Check(pass.IsOk(), "an offscreen pass begins");
        if (pass) {
            CommandContext& commands = *pass.Value();
            auto opened = commands.BeginNativeCommands();
            Check(opened.IsOk(), "BeginNativeCommands opens inside an attachment pass");
            if (opened) {
                commands.EndNativeCommands();
            }
        }

        Check(pass && device.EndFrame(), "the offscreen pass ends");
        device.Retire(target.Value());
    }

    device.Retire(source.Value());
    device.Retire(destination.Value());
}

} // namespace

uint32 RunNativeInteropChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    const uint64 validationBefore = device.ValidationErrorCount();
    const NativeApi api = ExpectedApi(device.Info().backend);
    Check(device.Caps().features.nativeInterop == (api != NativeApi::None),
          "nativeInterop is set for D3D11, D3D12, Vulkan and Metal only");
    if (device.Caps().features.nativeInterop) {
        RunSupported(device, allocator, api);
    } else {
        RunUnsupported(device);
    }

    auto idle = device.WaitIdle();
    Check(idle.IsOk(), "wait idle");
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  %s native interop: %u failures\n", name, failures);
    return failures;
}

} // namespace sandbox
