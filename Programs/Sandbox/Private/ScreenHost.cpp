#include "ScreenHost.h"

#include "MemoryPlatformTexture.h"
#include "PinnedWarpDevice.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Move.h>
#include <D3D11Graphics/D3D11Device.h>
#include <D3D12Graphics/D3D12Device.h>
#include <GameFonts/GameFontService.h>
#include <Gameplay/Camera/PlayerCamera.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <MetalGraphics/MetalDevice.h>
#include <Platform/Clock.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/ViewResolution.h>
#include <UiRender/UiHdrSettings.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/ShowDebugTexts.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Camera/NearClipPlane.h>
#include <VulkanGraphics/VulkanDevice.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Meshes/MeshRenderCache.h>
#include <WorldIntegration/Rendering/PostProcessView.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/SceneLoadsInFlight.h>
#if SANDBOX_OPENGL
#include <OpenGLGraphics/OpenGLDevice.h>
#endif

namespace sandbox::screen {

namespace {

inline constexpr LogCategory LogSandboxScreen{"Sandbox.Screen"};

// 표시를 기다리는 동안 창 메시지를 처리하는 간격과, 그냥 진행하는 상한이다(BeginInput).
constexpr uint32 DisplayWaitStepMs = 4;
constexpr uint64 DisplayWaitLimitMs = 1000;

// Sandbox 장면이다(18.5절 1항). 카메라(PlayerStart 원점, +X를 본다) 앞 500 cm에 cube 셋, 그 위에
// Pending 텍스처 cube 하나, 아래 100 cm에 바닥 plane(20 m × 20 m, 중간 회색 0.18)을 둔다.
constexpr SceneObject Scene[] = {
    {render::BuiltinMesh::Plane,
     Vec3d(SceneCubeDistance, 0.0, -100.0),
     Vec3d(20.0, 20.0, 1.0),
     {0.18f, 0.18f, 0.18f, 1.0f}},
    {render::BuiltinMesh::Cube,
     Vec3d(SceneCubeDistance, 0.0, 0.0),
     Vec3d(1.0, 1.0, 1.0),
     {SceneCenterColor[0], SceneCenterColor[1], SceneCenterColor[2], 1.0f}},
    {render::BuiltinMesh::Cube,
     Vec3d(SceneCubeDistance, -SceneRightOffset, 0.0),
     Vec3d(1.0, 1.0, 1.0),
     {0.25f, 1.0f, 4.0f, 1.0f}},
    {render::BuiltinMesh::Cube,
     Vec3d(SceneCubeDistance, SceneRightOffset, 0.0),
     Vec3d(1.0, 1.0, 1.0),
     {SceneRightColor[0], SceneRightColor[1], SceneRightColor[2], 1.0f}},
    {render::BuiltinMesh::Cube,
     Vec3d(SceneCubeDistance, 0.0, 200.0),
     Vec3d(1.0, 1.0, 1.0),
     {1.0f, 1.0f, 1.0f, 1.0f},
     render::BuiltinTexture::White2D,
     true}};

// 엔진 절차 텍스처의 색이다(선형 RGBA — RGBA8Unorm에 정확히 담긴다).
constexpr float Red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
constexpr float Green[4] = {0.0f, 1.0f, 0.0f, 1.0f};
constexpr float Blue[4] = {0.0f, 0.0f, 1.0f, 1.0f};
constexpr float White[4] = {1.0f, 1.0f, 1.0f, 1.0f};
constexpr float Cyan[4] = {0.0f, 1.0f, 1.0f, 1.0f};
constexpr float Magenta[4] = {1.0f, 0.0f, 1.0f, 1.0f};
constexpr float Yellow[4] = {1.0f, 1.0f, 0.0f, 1.0f};
// cube 면 순서(+X, -X, +Y, -Y, +Z, -Z)의 색이다.
constexpr const float* CubeFaceColors[6] = {Red, Cyan, Green, Magenta, Blue, Yellow};
constexpr const float* LayerColors[4] = {Red, Green, Blue, White};
// 2D 절차 텍스처의 크기와 mip 수, 배열 층·cube 배열 cube·volume 깊이 수다.
constexpr uint32 Engine2DSize = 4;
constexpr uint32 Engine2DMips = 3;
constexpr uint32 EngineArrayLayers = 3;
constexpr uint32 EngineCubeArrayCubes = 2;
constexpr uint32 EngineVolumeDepth = 4;

void CopyColor(const float* from, float (&value)[4]) noexcept {
    for (uint32 channel = 0; channel < 4; ++channel) {
        value[channel] = from[channel];
    }
}

// 절차 텍스처의 texel이다(context는 InspectorView).
void EngineTexel(void* context, uint32 level, uint32 slice, uint32 x, uint32 y, uint32 z,
                 float (&value)[4]) noexcept {
    switch (*static_cast<const InspectorView*>(context)) {
    case InspectorView::Texture2D:
        CopyColor(level == 0 ? ((x + y) % 2 == 0 ? Red : Green) : (level == 1 ? Blue : White),
                  value);
        return;
    case InspectorView::Hdr2D:
        value[0] = InspectorHdrColor[0];
        value[1] = InspectorHdrColor[1];
        value[2] = InspectorHdrColor[2];
        value[3] = 1.0f;
        return;
    case InspectorView::Texture2DArray:
        CopyColor(LayerColors[slice % 4], value);
        return;
    case InspectorView::Cube:
        CopyColor(CubeFaceColors[slice % graphics::CubeFaceCount], value);
        return;
    case InspectorView::CubeArray:
        CopyColor(slice < graphics::CubeFaceCount ? CubeFaceColors[slice] : White, value);
        return;
    case InspectorView::Volume:
        CopyColor(LayerColors[z % 4], value);
        return;
    case InspectorView::None:
        break;
    }
}

// 절차 텍스처의 메모리 플랫폼 데이터 설정이다(점 표본·clamp — SM6과 같다).
MemoryTextureSpec EngineSpec(InspectorView view) noexcept {
    MemoryTextureSpec spec;
    spec.sampler.filter = TextureSamplerFilter::Point;
    spec.sampler.addressU = TextureAddress::Clamp;
    spec.sampler.addressV = TextureAddress::Clamp;
    spec.sampler.addressW = TextureAddress::Clamp;
    switch (view) {
    case InspectorView::Texture2D:
        spec.width = spec.height = Engine2DSize;
        spec.mips = Engine2DMips;
        break;
    case InspectorView::Hdr2D:
        spec.format = graphics::PixelFormat::RGBA16Float;
        break;
    case InspectorView::Texture2DArray:
        spec.dimension = TextureDimension::Texture2DArray;
        spec.slices = EngineArrayLayers;
        break;
    case InspectorView::Cube:
        spec.dimension = TextureDimension::TextureCube;
        spec.slices = graphics::CubeFaceCount;
        break;
    case InspectorView::CubeArray:
        spec.dimension = TextureDimension::TextureCubeArray;
        spec.slices = graphics::CubeFaceCount * EngineCubeArrayCubes;
        break;
    case InspectorView::Volume:
        spec.dimension = TextureDimension::Volume;
        spec.depth = EngineVolumeDepth;
        break;
    case InspectorView::None:
        break;
    }

    return spec;
}

constexpr const char* EngineTextureNames[InspectorViewCount] = {"",
                                                                "Engine/Texture2D",
                                                                "Engine/Hdr2D",
                                                                "Engine/Texture2DArray",
                                                                "Engine/Cube",
                                                                "Engine/CubeArray",
                                                                "Engine/Volume"};

void CopyName(StringView name, char (&out)[MaxInspectorNameBytes]) noexcept {
    const usize bytes =
        name.ByteCount() < MaxInspectorNameBytes - 1 ? name.ByteCount() : MaxInspectorNameBytes - 1;
    for (usize index = 0; index < bytes; ++index) {
        out[index] = name.Data()[index];
    }

    out[bytes] = '\0';
}

Mat4 ToFloat(const Mat4d& matrix) noexcept {
    Mat4 out = Mat4::Zero();
    for (usize index = 0; index < 16; ++index) {
        out.m[index] = static_cast<float>(matrix.m[index]);
    }

    return out;
}

// 제출 프레임 번호 frame의 경로 카메라로 camera를 바꾸고 그 프레임 view가 cut인지 돌려준다.
bool ApplyCameraPath(ScreenCameraPath path, uint64 frame, CameraView& camera) noexcept {
    const double steps = static_cast<double>(frame);
    switch (path) {
    case ScreenCameraPath::Rotate:
        camera.rotation.yaw += ScreenPathRotateDegrees * steps;
        return false;
    case ScreenCameraPath::Fast:
        camera.location.y += ScreenPathFastStep * steps;
        return false;
    case ScreenCameraPath::Cut:
        if (frame < ScreenPathCutFrame) {
            camera.rotation.yaw += ScreenPathCutYaw;
        }

        return frame == ScreenPathCutFrame;
    case ScreenCameraPath::CutReference:
        return frame == ScreenPathCutFrame;
    case ScreenCameraPath::Sweep:
        if (frame < ScreenPathSweepFrames) {
            // 0에서 시작해 반 주기에 1이 되고 0으로 돌아온다. 양 끝에서 느려진다.
            const double turn = static_cast<double>(frame % ScreenPathSweepPeriod) /
                                static_cast<double>(ScreenPathSweepPeriod);
            const double reach = 0.5 - 0.5 * math::Cos(math::DegreesToRadians(360.0 * turn));
            camera.rotation.yaw += ScreenPathSweepYaw * reach;
            camera.location.x += ScreenPathSweepDistance * reach;
        }

        return false;
    case ScreenCameraPath::None:
        return false;
    }

    return false;
}

} // namespace

bool ParseScreenBackend(StringView text, ScreenBackend& backend) noexcept {
    struct Name {
        const char* text;
        ScreenBackend backend;
    };

    static constexpr Name Names[] = {{"auto", ScreenBackend::Auto},
                                     {"d3d12", ScreenBackend::D3D12},
                                     {"d3d12-warp", ScreenBackend::D3D12Warp},
                                     {"d3d11", ScreenBackend::D3D11},
                                     {"vulkan", ScreenBackend::Vulkan},
                                     {"opengl", ScreenBackend::OpenGL},
                                     {"metal", ScreenBackend::Metal}};
    for (const Name& name : Names) {
        if (text == StringView(name.text)) {
            backend = name.backend;
            return true;
        }
    }

    return false;
}

bool ParseScreenCameraPath(StringView text, ScreenCameraPath& path) noexcept {
    struct Name {
        const char* text;
        ScreenCameraPath path;
    };

    static constexpr Name Names[] = {{"rotate", ScreenCameraPath::Rotate},
                                     {"fast", ScreenCameraPath::Fast},
                                     {"cut", ScreenCameraPath::Cut},
                                     {"cut-reference", ScreenCameraPath::CutReference}};
    for (const Name& name : Names) {
        if (text == StringView(name.text)) {
            path = name.path;
            return true;
        }
    }

    return false;
}

const char* ScreenBackendName(ScreenBackend backend) noexcept {
    switch (backend) {
    case ScreenBackend::Auto:
        return "Auto";
    case ScreenBackend::D3D12:
        return "D3D12";
    case ScreenBackend::D3D12Warp:
        return "D3D12 WARP";
    case ScreenBackend::D3D11:
        return "D3D11";
    case ScreenBackend::Vulkan:
        return "Vulkan";
    case ScreenBackend::OpenGL:
        return "OpenGL ES";
    case ScreenBackend::Metal:
        return "Metal";
    }

    return "Unknown";
}

// backend 하나로 장치를 만든다. 순서대로 고를 때(quietUnsupported)는 이 플랫폼에 없는 backend의
// Unsupported를 경고하지 않는다(Windows Auto가 Metal을 먼저 시도해도 경고가 남지 않는다).
namespace {

Result<UniquePtr<graphics::Device>>
CreateOneScreenDevice(Allocator& allocator, ScreenBackend backend, ScreenValidation validation,
                      bool quietUnsupported,
                      const graphics::VulkanExtensionRequests* vulkanExtensions) noexcept {
    graphics::DeviceDesc desc;
    desc.enableValidation = validation != ScreenValidation::Off;
    desc.enableGpuValidation = validation == ScreenValidation::Gpu;
    desc.preferSoftware = backend == ScreenBackend::D3D12Warp;
    desc.vulkanExtensions = vulkanExtensions;
    graphics::DeviceCreateReport report;
    Result<UniquePtr<graphics::Device>> created =
        Result<UniquePtr<graphics::Device>>::Failure(ErrorCode::Unsupported);
    // 고정한 WARP를 쓰지 못하면 Windows의 판으로 넘어가지 않는다(까닭은 PreparePinnedWarp가
    // 남긴다).
    if (desc.preferSoftware && !PreparePinnedWarp()) {
        return created;
    }

    switch (backend) {
    case ScreenBackend::D3D12:
    case ScreenBackend::D3D12Warp:
        created = graphics::CreateD3D12Device(allocator, desc, &report);
        break;
    case ScreenBackend::D3D11:
        created = graphics::CreateD3D11Device(allocator, desc, &report);
        break;
    case ScreenBackend::Vulkan:
        created = graphics::CreateVulkanDevice(allocator, desc, &report);
        break;
    case ScreenBackend::Metal:
        created = graphics::CreateMetalDevice(allocator, desc, &report);
        break;
    case ScreenBackend::Auto:
        break;
    case ScreenBackend::OpenGL:
#if SANDBOX_OPENGL
        created = graphics::CreateOpenGLDevice(allocator, desc, &report);
#endif
        break;
    }

    if (!created && !(quietUnsupported && created.Error() == ErrorCode::Unsupported)) {
        Log::Warning(LogSandboxScreen,
                     "The {Backend} device could not be created at {Stage}: {Error} ({Detail})",
                     ScreenBackendName(backend), StringView(report.stage),
                     ErrorCodeName(created.Error()), StringView(report.detail));
    }

    return created;
}

} // namespace

Result<UniquePtr<graphics::Device>>
CreateScreenDevice(Allocator& allocator, ScreenBackend backend, ScreenValidation validation,
                   const graphics::VulkanExtensionRequests* vulkanExtensions) noexcept {
    if (backend != ScreenBackend::Auto) {
        return CreateOneScreenDevice(allocator, backend, validation, false, vulkanExtensions);
    }

    // macOS는 Metal이 먼저다(다른 플랫폼은 Metal이 Unsupported로 조용히 넘어간다).
    constexpr ScreenBackend Order[] = {ScreenBackend::Metal, ScreenBackend::D3D12,
                                       ScreenBackend::Vulkan, ScreenBackend::OpenGL};
    Result<UniquePtr<graphics::Device>> created =
        Result<UniquePtr<graphics::Device>>::Failure(ErrorCode::Unsupported);
    for (ScreenBackend candidate : Order) {
        created = CreateOneScreenDevice(allocator, candidate, validation, true, vulkanExtensions);
        if (created) {
            break;
        }
    }

    return created;
}

Result<UniquePtr<graphics::Device>>
CreateScreenDeviceInOrder(Allocator& allocator, Span<const graphics::Backend> order,
                          ScreenValidation validation,
                          const graphics::VulkanExtensionRequests* vulkanExtensions) noexcept {
    Result<UniquePtr<graphics::Device>> created =
        Result<UniquePtr<graphics::Device>>::Failure(ErrorCode::Unsupported);
    for (const graphics::Backend backend : order) {
        ScreenBackend screen = ScreenBackend::Auto;
        switch (backend) {
        case graphics::Backend::D3D12:
            screen = ScreenBackend::D3D12;
            break;
        case graphics::Backend::D3D11:
            screen = ScreenBackend::D3D11;
            break;
        case graphics::Backend::Vulkan:
            screen = ScreenBackend::Vulkan;
            break;
        case graphics::Backend::OpenGL:
            screen = ScreenBackend::OpenGL;
            break;
        case graphics::Backend::Metal:
            screen = ScreenBackend::Metal;
            break;
        }

        if (screen == ScreenBackend::Auto) {
            continue;
        }

        created = CreateOneScreenDevice(allocator, screen, validation, true, vulkanExtensions);
        if (created) {
            break;
        }
    }

    return created;
}

bool CanOpenEngineShaders(const render::EngineShaderHost& host) noexcept {
    return host.Provider() != nullptr || host.CookedLibraries() != nullptr;
}

Result<ScreenView> MakeScreenView(const CameraView& camera, uint32 width, uint32 height) noexcept {
    if (width == 0 || height == 0) {
        return Result<ScreenView>::Failure(ErrorCode::InvalidArgument);
    }

    // UE 기본 종횡비 축(수평 FOV 유지): 화면 비율로 세로 계수를 정한다(18.5절 2항).
    auto projection =
        TryMakePerspective(math::DegreesToRadians(camera.fov) * 0.5, static_cast<double>(width),
                           static_cast<double>(height),
                           ResolvePerspectiveNearClipPlane(camera.perspectiveNearClipPlane));
    if (!projection) {
        return Result<ScreenView>::Failure(projection.Error());
    }

    const Mat4d viewRotation = MakeViewRotation(camera.rotation);
    ScreenView view;
    view.origin = camera.location;
    view.relativeWorldToClip = viewRotation * projection.Value();
    view.mirrored = viewRotation.Determinant() < 0.0;
    return Result<ScreenView>::Success(view);
}

Span<const SceneObject> SandboxScene() noexcept {
    return Span<const SceneObject>(Scene);
}

bool IsNormalMapSwizzle(const graphics::ChannelSwizzle& swizzle) noexcept {
    return swizzle.red == graphics::SwizzleSource::Red &&
           swizzle.green == graphics::SwizzleSource::Green &&
           swizzle.blue == graphics::SwizzleSource::Zero &&
           swizzle.alpha == graphics::SwizzleSource::One;
}

void DescribeInspectorTexture(graphics::PixelFormat format, const graphics::ChannelSwizzle& swizzle,
                              InspectorTexture& out) noexcept {
    const graphics::PixelFormatInfo& info = graphics::GetPixelFormatInfo(format);
    out.swizzle = swizzle;
    out.integerScale = 1.0f;
    out.display = render::TextureInspectorDisplay::Ldr;
    switch (info.shaderType) {
    case graphics::PixelShaderType::Uint:
    case graphics::PixelShaderType::Int: {
        out.component = info.shaderType == graphics::PixelShaderType::Uint
                            ? InspectorComponent::Uint
                            : InspectorComponent::Int;
        // 성분 bit 수의 최대값(부호 있는 형식은 양수 최대값)으로 나눈다.
        const uint32 texelBytes = info.blockBytes == 0 ? 1u : info.blockBytes;
        uint32 count = 0;
        for (uint8 bits = info.channels; bits != 0; bits = static_cast<uint8>(bits >> 1)) {
            count += bits & 1u;
        }

        const uint32 componentBits = count == 0 ? 8u : (texelBytes * 8u) / count;
        const double maximum = info.shaderType == graphics::PixelShaderType::Uint
                                   ? static_cast<double>((uint64{1} << componentBits) - 1)
                                   : static_cast<double>((uint64{1} << (componentBits - 1)) - 1);
        out.integerScale = static_cast<float>(1.0 / maximum);
        return;
    }

    default:
        out.component = InspectorComponent::Float;
        if (IsNormalMapSwizzle(swizzle)) {
            // Normal sampler type 계약(쿠킹 swizzle rg01)은 형식과 무관하다(BC5·BGRA8·RGBA16F).
            out.display = render::TextureInspectorDisplay::Normal;
        } else if (info.componentType == graphics::PixelComponentType::Float ||
                   info.componentType == graphics::PixelComponentType::Ufloat) {
            out.display = render::TextureInspectorDisplay::Hdr;
        }

        return;
    }
}

ScreenHost::ScreenHost(Allocator& allocator, graphics::Device& device,
                       const render::EngineShaderHost& host,
                       const render::RendererStartupSettings& startup,
                       const render::TemporalUpscalerRegistry* upscalers,
                       const render::PathTracingDenoiserRegistry* denoisers) noexcept
    : device_(device), renderer_(allocator, host, startup, upscalers, denoisers),
      lane_(allocator, device), ui_(allocator, lane_, renderer_.Ui()), allocator_(allocator),
      scenePostLayers_(allocator), hudSwap_(allocator), inspectors_(allocator),
      notices_(allocator) {
    for (uint32& entry : engineEntries_) {
        entry = NoInspectorEntry;
    }
}

ScreenHost::~ScreenHost() noexcept {
    if (!started_) {
        return;
    }

    // 엔진 종료 hook을 거치지 않은 경우(엔진 초기화 실패 등)의 같은 종료 순서다(5.5절).
    BlockFrames();
    (void)WaitFramesIdle();
    for (;;) {
        auto drained = DrainRetires();
        if (!drained || drained.Value() == 0) {
            break;
        }
    }

    (void)CloseResources();
    (void)Stop();
}

Result<void> ScreenHost::Start(platform::Window& window, render::RenderLaneMode mode,
                               render::RenderLanePump pump) noexcept {
    render::RenderLaneConfig config;
    config.mode = mode;
    config.processor = &renderer_;
    config.pump = pump;
    config.frameSlots = ScreenFrameSlots;
    auto started = lane_.Start(config);
    if (started) {
        started = lane_.SetFramesInFlight(framesInFlight_);
    }

    if (!started) {
        Log::Error(LogSandboxScreen, "The render lane could not start: {Error}",
                   ErrorCodeName(started.Error()));
        return started;
    }

    window_ = &window;
    started_ = true;
    // 창 스왑체인은 UI 창 표면이다(18.5절 9항). 생성 대기가 lane 시작 작업(엔진 셰이더 준비)도
    // 기다린다.
    if (auto created = CreateWindowSurface(window); !created) {
        failed_ = true;
        return created;
    }

    if (overlayEnabled_) {
        auto overlay = UniquePtr<ScreenOverlay>::TryMake(allocator_, allocator_);
        if (!overlay) {
            failed_ = true;
            return Result<void>::Failure(overlay.Error());
        }

        if (auto made = overlay.Value()->Create(); !made) {
            failed_ = true;
            Log::Error(LogSandboxScreen, "The screen overlay could not be created: {Error}",
                       ErrorCodeName(made.Error()));
            return made;
        }

        overlay_ = Move(overlay.Value());
    }

    // 다음 단계의 쿠킹 텍스처가 들어올 자리의 Pending handle이다(장치 자원을 잇지 않는다 — typed
    // 대체로 그려진다).
    auto pending = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (pending) {
        pending_ = pending.Value();
    }

    AddEngineTextures();

    Log::Info(LogSandboxScreen, "Screen rendering started on {Backend} ({Width}x{Height}, {Mode})",
              graphics::BackendName(device_.Info().backend), width_, height_,
              mode == render::RenderLaneMode::Thread ? "thread" : "inline");
    return Result<void>::Success();
}

void ScreenHost::BeginInput(const render::RenderLanePump& pump) noexcept {
    if (IsRunning() && !surfaceLost_ && renderer_.IsPaced()) {
        const uint64 start = platform::MonotonicMilliseconds();
        while (!displayGate_.Wait(DisplayWaitStepMs)) {
            if (pump.pump != nullptr) {
                pump.pump(pump.context);
            }

            if (platform::MonotonicMilliseconds() - start >= DisplayWaitLimitMs) {
                break;
            }
        }
    }

    inputTime_ = platform::MonotonicNanoseconds();
}

void ScreenHost::SubmitFrame(GameInstanceClient* client) noexcept {
    if (!started_ || failed_ || surfaceLost_ || width_ == 0 || height_ == 0) {
        ShareSceneView(client, nullptr);
        return;
    }

    ProcessNotices();
    auto ticket = lane_.BeginFrame();
    if (!ticket) {
        failed_ = true;
        Log::Error(LogSandboxScreen, "Screen rendering stopped: the render lane failed ({Error})",
                   ErrorCodeName(ticket.Error()));
        ShareSceneView(client, nullptr);
        return;
    }

    CameraView camera;
    sceneFade_ = render::ViewFade{};
    sceneLodDistanceFactor_ = 1.0;
    scenePostLayers_.Clear();
    if (client != nullptr) {
        PlayerCamera player;
        player.view = camera;
        if (auto found = FindPlayerCamera(*client, player, &scenePostLayers_); !found) {
            Log::Error(LogSandboxScreen,
                       "Camera post process layers could not be collected ({Error}); the scene "
                       "draws without them",
                       ErrorCodeName(found.Error()));
        }

        camera = player.view;
        sceneLodDistanceFactor_ = player.lodDistanceFactor;
        sceneFade_.overlayColor[0] = player.fade.r;
        sceneFade_.overlayColor[1] = player.fade.g;
        sceneFade_.overlayColor[2] = player.fade.b;
        sceneFade_.overlayColor[3] = player.fade.a;
    }

    auto view = MakeScreenView(camera, width_, height_);
    // 내장 큐브 장면은 게임 월드가 없는 화면 시험만 그린다. 월드가 있으면 Renderer 장면이 준비될
    // 때까지 검은 화면이다(RenderBase 18.5절 1항).
    const bool builtinScene = !hudOnly_ && scenes_ == nullptr;
    const Span<const SceneObject> scene = builtinScene ? SandboxScene() : Span<const SceneObject>();
    FrameArena& arena = lane_.Arena(ticket.Value());
    auto items = arena.TryNewArray<ScreenItem>(scene.Size());
    if (!view || !items) {
        lane_.AbandonFrame(Move(ticket.Value()));
        ShareSceneView(client, nullptr);
        return;
    }

    for (usize index = 0; index < scene.Size(); ++index) {
        const SceneObject& object = scene[index];
        ScreenItem& item = items.Value()[index];
        // 카메라 상대 local → world(회전 없음): scale 뒤 (위치 − 카메라 위치)로 옮긴다.
        Mat4d local = Mat4d::Scale(object.scale);
        const Vec3d relative = object.location - view.Value().origin;
        local.m[12] = relative.x;
        local.m[13] = relative.y;
        local.m[14] = relative.z;
        const Mat4 localToClip = ToFloat(local * view.Value().relativeWorldToClip);
        for (uint32 row = 0; row < 4; ++row) {
            for (uint32 column = 0; column < 4; ++column) {
                item.constants.localToClip[row][column] = localToClip.m[row * 4 + column];
            }
        }

        for (uint32 channel = 0; channel < 4; ++channel) {
            item.constants.color[channel] = object.color[channel];
        }

        item.mesh = object.mesh;
        item.builtin = object.builtin;
        item.texture = object.pendingTexture ? pending_ : render::RenderHandle{};
        // 물체 행렬식과 view 행렬식 부호가 다르면 감김이 뒤집힌다(UE StaticMeshSceneProxy).
        item.reverseCull = (local.Determinant() < 0.0) != view.Value().mirrored;
    }

    ScreenPacket packet;
    packet.window = surface_;
    packet.width = width_;
    packet.height = height_;
    // 막대는 고른 텍스처의 상태라 월드 장면을 보는 동안은 뜻이 없다.
    const bool overlay =
        overlay_ && overlayVisible_ && (builtinScene || selected_ < inspectors_.Size());
    // UI와 게임이 보는 시점은 게임 장면을 그리는 시점(--camera-path를 더한 카메라)과 같다.
    CameraView gameCamera = camera;
    if (scenes_ != nullptr) {
        (void)ApplyCameraPath(cameraPath_, SceneFrame(), gameCamera);
    }

    auto movedView = MakeScreenView(gameCamera, width_, height_);
    const ScreenView& gameView = movedView ? movedView.Value() : view.Value();
    // 게임 장면을 그리지 않는 프레임에는 시점이 없다.
    ShareSceneView(client, scenes_ != nullptr ? &gameView : nullptr);
    if (overlay || gameViewport_ != nullptr) {
        auto recorded = RecordUi(arena, overlay, client, gameView, packet.surfaces);
        if (recorded) {
            packet.ui = Move(recorded.Value());
        } else if (!overlayWarned_) {
            overlayWarned_ = true;
            Log::Warning(LogSandboxScreen, "The screen UI was left out of a frame: {Error}",
                         ErrorCodeName(recorded.Error()));
        }
    }

    packet.items = items.Value();
    packet.clear = builtinScene ? graphics::ClearColor{SceneClearColor[0], SceneClearColor[1],
                                                       SceneClearColor[2], 1.0f}
                                : graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
    packet.tonemap = tonemap_;
    packet.capture = capture_;
    packet.generatedCapture = generatedCapture_;
    packet.inputTime = inputTime_;
    packet.captureSlot = captureSlot_;
    packet.number = submitted_ + 1;
    packet.inspecting = selected_ < inspectors_.Size();
    if (packet.inspecting) {
        packet.inspector = inspectors_[selected_].texture;
    }

    packet.inspectorLayer = inspectorLayer_;
    packet.inspectorMip = inspectorMip_;
    // 게임 월드 렌더 장면(RS0b4d): 캐시를 올리고 packet을 만든다. 제출 결과를 Commit한다(실패면
    // 다음 프레임에 다시 싣는다).
    bool scenesBuilt = false;
    if (hudOnly_ && sceneCaches_ != nullptr) {
        // 장면 연결이 없어 새 판을 여기서 바꾼다(Docs/Design/RenderTargetTexture 6.1절). 앞
        // 프레임에 바꾼 옛 판은 이번 틱의 UI 해석기 갱신이 새 판을 이은 뒤라 놓아도 된다.
        sceneCaches_->ReleaseRetired(hudSwap_.retired);
        sceneCaches_->PublishNext(
            [](void*, AssetId, const MaterialRenderInfo&) noexcept {
                return MaterialNextVerdict::Publish;
            },
            nullptr, hudSwap_);
        sceneCaches_->Update();
    }

    if (scenes_ != nullptr && sceneCaches_ != nullptr) {
        sceneCaches_->Update();
        scenes_->Update();
        sceneCamera_ = camera;
        scenePathCut_ = ApplyCameraPath(cameraPath_, SceneFrame(), sceneCamera_);
        sceneCut_ = scenePathCut_ || sceneCamera_.cameraCut;
        // Subsurface profile atlas 표본 채널은 설정 render.subsurface.profile.sampling_channel이다
        // (Docs/Design/Renderer 32.6.9절, 전달은 32.6.10절). 다른 렌더 설정처럼 장면이 있을 때 게임
        // lane에서 읽는다 (장면 없는 화면 시험은 CVar snapshot이 없다).
        packet.subsurfaceSamplingChannel = render::SubsurfaceSamplingChannelSetting();
        // 장치 기본 이방성(render.max_anisotropy — Renderer 33.2절)도 같이 싣는다.
        packet.maxAnisotropy = render::MaxAnisotropySetting();
        // sparse volume texture 설정(render.sparse_volume_texture — Renderer 48.8절 4)도 싣는다.
        packet.sparseVolumeTextures = render::SparseVolumeTextureSetting();
        packet.sparseVolumeTextureStreaming = render::SparseVolumeTextureStreamingSetting();
        // 지형 렌더 설정(terrain.* — Renderer 45.2.9절)도 같이 싣는다.
        packet.terrain = render::TerrainRenderSettingsFromCVars();
        // 후처리 사슬 설정(Renderer 41.6c절 개정 606)도 같이 싣는다.
        packet.postChain = render::PostChainSettingsFromCVars();
        // 볼륨 구름 설정(Renderer 44.5f절 VC6h2)도 같이 싣는다.
        packet.volumetricCloud = render::VolumetricCloudSettingsFromCVars();
        // 그 밖의 실행 중 렌더러 설정(그림자·안개·SSR 등 — Renderer 53.1절 FU1)도 같이 싣는다.
        packet.system = render::RendererSystemSettingsFromCVars();
        // 프레임 생성 설정(render.frame_generation — Renderer 57.7절)도 같이 싣는다.
        render::FillFrameGenerationSettings(packet.frameGeneration);
        scenes_->SetVirtualTextureTileSettings(packet.system.virtualTexture.TileSettings());
        UpdateHdrOutput();
        contentReadyThisFrame_ = false;
        loadFreeThisFrame_ = false;
        RenderSceneFrame frame;
        if (auto built = scenes_->BuildFrame(arena, &SceneViewOf, this, frame); built) {
            packet.scenes = frame.packets;
            packet.removedScenes = frame.removedScenes;
            scenesBuilt = true;
        } else {
            scenes_->Commit(false);
            if (!scenesWarned_) {
                scenesWarned_ = true;
                Log::Warning(LogSandboxScreen, "Render scene packets could not be built: {Error}",
                             ErrorCodeName(built.Error()));
            }
        }
    }

    if (renderer_.IsPaced()) {
        packet.ticket = displayGate_.Begin();
    }

    const bool submitted =
        lane_.SubmitFrame(Move(ticket.Value()), Move(packet), &RenderScreen).IsOk();
    if (scenesBuilt) {
        scenes_->Commit(submitted);
    }

    loadFreeFrames_ = loadFreeThisFrame_ && scenesBuilt && submitted ? loadFreeFrames_ + 1 : 0;
    if (contentReadyThisFrame_ && !(scenesBuilt && submitted)) {
        // 그리지 못한 프레임이다. 다음 프레임을 다시 첫 프레임으로 본다.
        contentReady_ = false;
        contentDrawn_ = false;
    }

    if (contentDrawn_ && scenesBuilt && submitted) {
        ++contentFrames_;
    }

    if (!submitted) {
        failed_ = true;
        Log::Error(LogSandboxScreen, "A screen frame could not be submitted");
        return;
    }

    ++submitted_;
}

void ScreenHost::SetInspector(InspectorView view, uint32 layer, uint32 mip) noexcept {
    const uint32 index = static_cast<uint32>(view);
    SetInspectorEntry(index < InspectorViewCount ? engineEntries_[index] : NoInspectorEntry, layer,
                      mip);
}

void ScreenHost::SetInspectorEntry(uint32 index, uint32 layer, uint32 mip) noexcept {
    if (index >= inspectors_.Size()) {
        selected_ = NoInspectorEntry;
        inspectorLayer_ = 0;
        inspectorMip_ = 0;
        return;
    }

    selected_ = index;
    const InspectorTexture& texture = inspectors_[index].texture;
    inspectorMip_ = mip < texture.mips ? mip : texture.mips - 1;
    const uint32 layers = InspectorLayerCount(texture, inspectorMip_);
    inspectorLayer_ = layer < layers ? layer : layers - 1;
}

uint32 ScreenHost::EngineEntry(InspectorView view) const noexcept {
    const uint32 index = static_cast<uint32>(view);
    return index < InspectorViewCount ? engineEntries_[index] : NoInspectorEntry;
}

uint32 ScreenHost::PendingUploads() const noexcept {
    uint32 count = 0;
    for (const InspectorEntry& entry : inspectors_) {
        count += entry.state == InspectorEntryState::Pending ? 1u : 0u;
    }

    return count;
}

uint32 ScreenHost::SceneViewOf(void* user, World& world, Span<render::ViewDesc> views) noexcept {
    // 화면 view 하나다(Docs/Design/Renderer 41.6b절 RS14b — 칸은 연결이 시간을 채워 준다).
    render::ViewDesc& out = views[0];
    auto& host = *static_cast<ScreenHost*>(user);
    if (host.width_ == 0 || host.height_ == 0) {
        return 0;
    }

    // 화면 비율(Docs/Design/Renderer 29.8절 RS6c): 출력은 창 전체이고 render 사각형은
    // render.screen_percentage(0이면 표시 픽셀 수의 자동 비율)로 줄이거나 늘린다.
    const IntVec2 output(static_cast<int32>(host.width_), static_cast<int32>(host.height_));
    const float percentage = render::ScreenPercentageSetting();
    float fraction = percentage > 0.0f ? percentage / 100.0f
                                       : render::AutoResolutionFraction(int64{output.x} * output.y);
    // 외부 업스케일러 품질 모드(Docs/Design/Renderer 50.5절 4): Custom이 아니면 그 모드 비율이고,
    // 못 얻으면 (방식, 모드)마다 Warning 한 번과 화면 비율이다.
    const render::TemporalUpscalerMethod upscaler = render::TemporalUpscalerSetting();
    const render::UpscalerQualityMode quality = render::UpscalerQualitySetting();
    const float upscalerSharpness = render::FsrSharpnessSetting();
    if (quality != render::UpscalerQualityMode::Custom) {
        if (auto qualityFraction = render::TemporalUpscalerQualityFraction(upscaler, quality)) {
            fraction = qualityFraction.Value();
            host.upscalerQualityWarned_ = NumericLimits<uint32>::Max();
        } else {
            const uint32 key = (static_cast<uint32>(upscaler) << 8) | static_cast<uint32>(quality);
            if (host.upscalerQualityWarned_ != key) {
                host.upscalerQualityWarned_ = key;
                Log::Warning(LogSandboxScreen,
                             "render.upscaler_quality {Quality} has no render fraction for the "
                             "{Upscaler} temporal upscaler ({Error}); the scene uses "
                             "render.screen_percentage",
                             static_cast<int32>(quality),
                             render::TemporalUpscalerMethodName(upscaler),
                             ErrorCodeName(qualityFraction.Error()));
            }
        }
    } else {
        host.upscalerQualityWarned_ = NumericLimits<uint32>::Max();
    }

    // 렌즈 왜곡이 화면 가운데를 확대하는 만큼 더 촘촘하게 그린다(51.7.5절 PP4c — 설정
    // render.lens_distortion.affect_screen_percentage).
    render::FillViewLensSettings(out.lensSettings);
    render::FillViewBloomSettings(out.bloomSettings);
    const double tanHalfFov = math::Tan(math::DegreesToRadians(host.sceneCamera_.fov) * 0.5);
    fraction *= render::LensDistortionResolutionScale(out.lensSettings, tanHalfFov,
                                                      tanHalfFov * output.y / output.x, output);

    render::ScaledViewRect rect;
    if (!render::ScaleViewRect(IntVec2(0, 0), output, fraction, rect)) {
        if (host.screenPercentageWarned_ != percentage) {
            host.screenPercentageWarned_ = percentage;
            Log::Warning(LogSandboxScreen,
                         "render.screen_percentage {Percentage} is outside 1 to 400; the scene "
                         "renders at 100 percent",
                         percentage);
        }

        rect.min = IntVec2(0, 0);
        rect.size = output;
    } else {
        // 받아들인 값이면 마커를 지운다 — 같은 범위 밖 값으로 돌아오면 다시 알린다.
        host.screenPercentageWarned_ = 0.0f;
    }

    host.sceneRenderSize_ = rect.size;
    out.id = render::ViewId{SlotHandle{0, 1}};
    // 톤 매핑 LUT 설정과 카메라 fade(Docs/Design/Renderer 51.8.2절 PP5a)다.
    render::FillViewColorSettings(out.colorSettings);
    // 창이 HDR로 나오면 view도 그 화면에 맞춘다(51.8.17절). 갈무리는 SDR 그림이라 view도 SDR로
    // 그린다.
    const ui::UiWindowOutput window = host.capture_.IsNull()
                                          ? host.ui_.LaneRenderer().WindowOutput(host.surface_)
                                          : ui::UiWindowOutput{};
    render::FillViewDisplayOutput(out.displayOutput, window.IsHdr() ? &window.display : nullptr);
    out.fade = host.sceneFade_;
    out.cameraLocation = host.sceneCamera_.location;
    out.cameraRotation = host.sceneCamera_.rotation;
    out.horizontalFov = math::DegreesToRadians(host.sceneCamera_.fov);
    out.lodDistanceFactor = host.sceneLodDistanceFactor_;
    out.nearPlane = ResolvePerspectiveNearClipPlane(host.sceneCamera_.perspectiveNearClipPlane);
    out.viewRectMin = rect.min;
    out.renderSize = rect.size;
    out.bufferSize = IntVec2(rect.min.x + rect.size.x, rect.min.y + rect.size.y);
    out.outputRectMin = IntVec2(0, 0);
    out.outputSize = output;
    // 양자화 dither grain·RS6d jitter의 프레임 번호다(UE ViewState 프레임 번호).
    out.frameIndex = static_cast<uint32>(host.SceneFrame());
    // 렌더 경로는 설정 render.path다(Docs/Design/Renderer 28.6절).
    out.renderPath = render::RenderPathSetting();
    out.editorView = host.editorView_;
    out.viewMode = host.viewMode_;
    out.showVolumeLightmapSamples = host.volumeLightmapSamples_;
    // 카메라가 앞 프레임과 이어지지 않으면 시간 누적을 버린다(게임 카메라의 cameraCut, 카메라 경로
    // --camera-path cut·cut-reference — 29.9절 RS6d3). 카메라 경로의 cut은 장면 view에 들어간 것만
    // 알린다(ScreenPathCutLog — 월드 화면 시험이 요구한다).
    out.cut = host.sceneCut_;
    if (host.scenePathCut_) {
        Log::Info(LogSandboxScreen, "Camera path cut applied at frame {Frame}", host.submitted_);
    }

    render::FillPostAntiAliasingSettings(out.post);
    // TAA 방식은 설정 render.temporal_aa.upsampling이다(Docs/Design/Renderer 29.9절 RS6d2).
    out.post.temporalUpsampling = render::TemporalUpsamplingSetting();
    // TemporalAA 자리 업스케일러·품질 모드는 설정
    // render.temporal_upscaler·upscaler_quality다(50.5절 UP1).
    out.post.temporalUpscaler = upscaler;
    out.post.upscalerQuality = quality;
    out.post.upscalerSharpness = upscalerSharpness;
    out.post.dlssModel = render::DlssModelSetting();
    // 출력 알파 전파는 설정 render.post_processing.propagate_alpha다(46.4절 HO1).
    out.post.propagateAlpha = render::PropagateAlphaSetting();
    out.post.quantizationDitherBits = render::QuantizationDitherBitsSetting();
    // Subsurface 투과 기준 거리는 설정
    // render.subsurface.transmittance_distance다(Docs/Design/Renderer 32.3절 RS9a1).
    out.subsurfaceTransmittanceDistance = render::SubsurfaceTransmittanceDistanceSetting();
    // SubsurfaceProfile 산란은 설정 render.subsurface.enable·scale이다(32.6.13절 RS9b2b).
    out.subsurfaceEnable = render::SubsurfaceEnableSetting();
    out.subsurfaceScale = render::SubsurfaceScaleSetting();
    // 게임 화면 view의 노출 전 배율은 직전 노출로 정한다(Docs/Design/Renderer 51.4.1절 PP1a — UE
    // 실제 view), 고정값은 설정 render.eye_adaptation.pre_exposure_override다.
    out.preExposureMode = render::PreExposureMode::Automatic;
    out.preExposureOverride = render::PreExposureOverrideSetting();
    // 노출 설정(51.4.6절 PP1f1·PP1f2 — render.eye_adaptation.*·render.auto_exposure.*)이다.
    render::FillViewExposureSettings(out.exposureSettings);
    render::FillViewDepthOfFieldSettings(out.depthOfFieldSettings);
    // 게임 화면은 매 프레임 이어서 갱신되므로 motion blur를 그린다(51.6.2절 PP3).
    render::FillViewMotionBlurSettings(out.motionBlurSettings);
    render::FillViewCustomDepthSettings(out.customDepthSettings);
    render::FillViewReflectionMixingSettings(out.reflectionMixingSettings);
    render::FillViewPostMaterialSettings(out.postMaterialSettings);
    out.realtimeUpdate = true;
    // 산란 해상도·passthrough 문턱은 설정
    // render.subsurface.half_res·subpixel_threshold다(32.8.3절).
    out.subsurfaceHalfRes = render::SubsurfaceHalfResSetting();
    out.subsurfaceSubpixelThreshold = render::SubsurfaceSubpixelThresholdSetting();
    // 분리형 표본 집합·입력 필터는 설정 render.subsurface.sample_set·filter다(32.8.4절).
    out.subsurfaceSampleSet = render::SubsurfaceSampleSetSetting();
    out.subsurfaceBilinearFilter = render::SubsurfaceBilinearFilterSetting();
    // Burley AFIS는 설정 render.subsurface.half_res.force_separable·burley.*다(32.9.2절).
    out.subsurfaceHalfResForceSeparable = render::SubsurfaceHalfResForceSeparableSetting();
    out.subsurfaceBurleyQuality = render::SubsurfaceBurleyQualitySetting();
    out.subsurfaceBurleyNumSamplesOverride = render::SubsurfaceBurleyNumSamplesOverrideSetting();
    out.subsurfaceBurleyMinMipsTileCount = render::SubsurfaceBurleyMinMipsTileCountSetting();
    out.subsurfaceBurleyProfileIdCache = render::SubsurfaceBurleyProfileIdCacheSetting();
    out.subsurfaceBurleyBilateralNormal = render::SubsurfaceBurleyBilateralNormalSetting();
    // 굴절 view의 분리 반투명은 설정 render.translucency.standard_separated다(28.4.1절 RS5c2).
    out.translucencyStandardSeparated = render::TranslucencyStandardSeparatedSetting();
    // AfterDOF·AfterMotionBlur 분리 반투명은 설정 render.translucency.separate다(28.4.2절 RS5c3).
    out.translucencySeparate = render::TranslucencySeparateSetting();
    out.translucencyAutoBeforeDepthOfField = render::TranslucencyAutoBeforeDepthOfFieldSetting();
    host.debugView_.ApplyTo(out);
    host.ApplyPostProcess(world, out);
    if (host.SceneContentStarting(world)) {
        // 빈 화면에 맞춘 노출을 이어받지 않는다(Docs/Design/Renderer 51.4.1절). Fixed인 동안에는
        // 노출 readback이 없어 내용이 준비된 다음 프레임도 새 view처럼 배율 1에서 시작한다.
        out.cut = true;
        out.preExposureMode = render::PreExposureMode::Fixed;
        out.preExposure = 1.0f;
    }

    return 1;
}

bool ScreenHost::IsLoadingFonts() const noexcept {
    return fonts_ != nullptr && fonts_->IsLoading();
}

bool ScreenHost::IsSceneLoading(World& world) const noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr || scenes_ == nullptr || sceneCaches_ == nullptr || cache_ == nullptr) {
        return true;
    }

    return scene->PendingLoads() != 0 || SceneLoadsInFlight(*scenes_, *sceneCaches_, *cache_) ||
           scenes_->SettlingTextures(scene->TextureWorld()) != 0 || !cache_->Streamer().IsSettled();
}

void ScreenHost::RestartSceneClock() noexcept {
    contentReady_ = false;
    contentDrawn_ = false;
    contentFrames_ = 0;
}

bool ScreenHost::SceneContentStarting(World& world) noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr || sceneCaches_ == nullptr) {
        return false;
    }

    if (scene->SceneId() != contentScene_) {
        contentScene_ = scene->SceneId();
        contentReady_ = false;
        contentDrawn_ = false;
        contentLoadSeen_ = false;
        contentFrames_ = 0;
    }

    const bool loading = scenes_ != nullptr && cache_ != nullptr &&
                         SceneLoadsInFlight(*scenes_, *sceneCaches_, *cache_);
    contentLoadSeen_ = contentLoadSeen_ || loading;
    loadFreeThisFrame_ = !loading && scene->PendingLoads() == 0;
    // 그림을 견주는 실행은 텍스처의 큰 mip까지 기다린다. 보통 실행은 기다리지 않는다: 움직이는
    // 물체가 있으면 스트리밍은 늘 조금씩 바뀐다.
    const bool streaming =
        sceneClockWhenReady_ && cache_ != nullptr && !cache_->Streamer().IsSettled();
    const bool waiting = loading || streaming;
    if (waiting && !contentDrawn_) {
        contentReady_ = false;
    }

    if (contentReady_) {
        return false;
    }

    if (!waiting) {
        contentReady_ = true;
        contentReadyThisFrame_ = true;
        // 에셋 메시가 없는 장면은 광원이나 지형, 코드로 만든 메시(월드 글자)가 들어온 뒤 끝난
        // 로드가 첫 내용이다.
        const bool meshes = sceneCaches_->Meshes().CountIn(MeshRenderState::Ready) != 0;
        const bool otherContent = scene->LiveLights() != 0 || scene->LiveTerrainComponents() != 0 ||
                                  scene->LivePrimitives() != 0;
        contentDrawn_ =
            meshes || (contentLoadSeen_ && scene->PendingPrimitives() == 0 && otherContent);
    }

    return true;
}

void ScreenHost::ApplyPostProcess(World& world, render::ViewDesc& out) noexcept {
    // 프로젝트 기본값 → 카메라 위치의 볼륨 → 카메라 층(숫자 설정과 텍스처·커브)을 view 후처리에
    // 싣는다(Docs/Design/Renderer 51.9.4절 — UE FSceneView::StartFinalPostprocessSettings와
    // ULocalPlayer::CalcSceneView). 실패하면 이번 프레임은 볼륨 없이 그리고 원인을 알린다.
    const Result<uint32> applied =
        ApplyWorldPostProcessToView(world, allocator_, scenePostLayers_.View(), out);
    const ErrorCode error = applied ? ErrorCode::None : applied.Error();
    if (error != postVolumeError_) {
        postVolumeError_ = error;
        if (error != ErrorCode::None) {
            Log::Error(LogSandboxScreen,
                       "Post process volumes could not be blended ({Error}); the scene draws "
                       "without them",
                       ErrorCodeName(error));
        }
    }

    if (!applied) {
        return;
    }

    // 카메라에 걸린 볼륨 수가 바뀔 때만 알린다(볼륨 경계를 지날 때 한 번).
    if (applied.Value() != postVolumeCount_) {
        postVolumeCount_ = applied.Value();
        Log::Info(LogSandboxScreen, "Post process volumes at the camera: {Count}",
                  postVolumeCount_);
    }
}

void ScreenHost::UpdateHdrOutput() noexcept {
    const ui::UiHdrOutputSettings settings = ui::ReadUiHdrOutput(
        render::HdrOutputSetting(), render::HdrPaperWhiteSetting(), ui::UiHdrEncoding::Hdr10);
    if (auto applied = ui_.SetHdrOutput(settings); !applied && !hdrOutputWarned_) {
        hdrOutputWarned_ = true;
        Log::Warning(LogSandboxScreen,
                     "The high dynamic range settings of the window could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

void ScreenHost::ProcessNotices() noexcept {
    if (!started_) {
        return;
    }

    notices_.Clear();
    if (!lane_.Notices().TakeAll(notices_)) {
        return;
    }

    renderer_.GpuTimes().Consume(notices_.View());
    if (cache_ != nullptr) {
        (void)cache_->HandleNotices(notices_.View());
    }

    if (sceneCaches_ != nullptr) {
        (void)sceneCaches_->HandleNotices(notices_.View());
    }

    if (scenes_ != nullptr) {
        scenes_->DeliverResults(notices_.View());
    }

    for (const render::RenderNotice& notice : notices_) {
        if (notice.kind != render::RenderNoticeKind::ResourceReady &&
            notice.kind != render::RenderNoticeKind::ResourceFailed) {
            continue;
        }

        for (InspectorEntry& entry : inspectors_) {
            if (entry.state != InspectorEntryState::Pending ||
                !(entry.texture.handle == notice.handle)) {
                continue;
            }

            entry.state = notice.kind == render::RenderNoticeKind::ResourceReady
                              ? InspectorEntryState::Ready
                              : InspectorEntryState::Failed;
            entry.error = notice.error;
            if (entry.state == InspectorEntryState::Failed) {
                Log::Warning(LogSandboxScreen, "Texture {Name} could not be uploaded: {Error}",
                             StringView(entry.name), ErrorCodeName(notice.error));
            }
        }
    }
}

Result<uint32> ScreenHost::AppendEntry(StringView name, const InspectorTexture& texture,
                                       InspectorEntryState state) noexcept {
    InspectorEntry entry;
    CopyName(name, entry.name);
    entry.texture = texture;
    entry.state = state;
    if (auto pushed = inspectors_.TryPushBack(entry); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(inspectors_.Size() - 1));
}

Result<uint32> ScreenHost::AddTexture(StringView name, const TexturePlatformData& data,
                                      PlatformBulkReader reader, void* context, bool cpuPlaceholder,
                                      render::CookedTextureIssue* issue) noexcept {
    if (issue != nullptr) {
        *issue = render::CookedTextureIssue::None;
    }

    if (!started_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    InspectorTexture texture;
    if (cpuPlaceholder) {
        texture.cpuPlaceholder = true;
        return AppendEntry(name, texture, InspectorEntryState::Placeholder);
    }

    PlatformTextureSource source(allocator_);
    if (auto made = MakePlatformTextureSource(data, reader, context, source); !made) {
        return Result<uint32>::Failure(made.Error());
    }

    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<uint32>::Failure(handle.Error());
    }

    auto upload =
        render::PrepareCookedTexture(allocator_, source.source, device_, handle.Value(), issue);
    if (!upload) {
        (void)lane_.Retire(handle.Value());
        return Result<uint32>::Failure(upload.Error());
    }

    texture.handle = handle.Value();
    texture.dimension = source.source.dimension;
    texture.width = source.source.width;
    texture.height = source.source.height;
    texture.depth = source.source.depth;
    texture.layers = source.source.dimension == graphics::TextureDimension::TextureCubeArray
                         ? source.source.slices / graphics::CubeFaceCount
                         : (source.source.dimension == graphics::TextureDimension::Texture2DArray
                                ? source.source.slices
                                : 1u);
    texture.mips = static_cast<uint32>(source.source.mips.Size());
    DescribeInspectorTexture(source.source.format, source.swizzle, texture);
    auto appended = AppendEntry(name, texture, InspectorEntryState::Pending);
    if (!appended) {
        (void)lane_.Retire(handle.Value());
        return appended;
    }

    if (auto posted = lane_.PostResource(Move(upload.Value()), &render::CreateCookedTextureOnLane);
        !posted) {
        (void)inspectors_.TryPopBack();
        (void)lane_.Retire(handle.Value());
        return Result<uint32>::Failure(posted.Error());
    }

    return appended;
}

Result<uint32> ScreenHost::AddCachedTexture(StringView name,
                                            const TextureRenderInfo& info) noexcept {
    if (!started_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    InspectorTexture texture;
    InspectorEntryState state = InspectorEntryState::Pending;
    switch (info.state) {
    case TextureRenderState::CpuPlaceholder:
        texture.cpuPlaceholder = true;
        return AppendEntry(name, texture, InspectorEntryState::Placeholder);
    case TextureRenderState::Uploading:
        state = InspectorEntryState::Pending;
        break;
    case TextureRenderState::Ready:
        state = InspectorEntryState::Ready;
        break;
    case TextureRenderState::Failed:
        state = InspectorEntryState::Failed;
        break;
    case TextureRenderState::Loading:
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (info.handle.IsNull()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    texture.handle = info.handle;
    texture.dimension = info.dimension;
    texture.width = info.width;
    texture.height = info.height;
    texture.depth = info.depth;
    texture.layers =
        info.dimension == graphics::TextureDimension::TextureCubeArray
            ? info.slices / graphics::CubeFaceCount
            : (info.dimension == graphics::TextureDimension::Texture2DArray ? info.slices : 1u);
    texture.mips = info.mips;
    DescribeInspectorTexture(info.format, info.swizzle, texture);
    auto appended = AppendEntry(name, texture, state);
    if (appended) {
        InspectorEntry& entry = inspectors_[appended.Value()];
        entry.cacheOwned = true;
        entry.error = info.error;
    }

    return appended;
}

Result<uint32> ScreenHost::AddUnchecked(StringView name, render::CookedTextureUpload&& upload,
                                        const InspectorTexture& texture) noexcept {
    if (!started_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<uint32>::Failure(handle.Error());
    }

    InspectorTexture entry = texture;
    entry.handle = handle.Value();
    upload.handle = handle.Value();
    auto appended = AppendEntry(name, entry, InspectorEntryState::Pending);
    if (!appended) {
        (void)lane_.Retire(handle.Value());
        return appended;
    }

    if (auto posted = lane_.PostResource(Move(upload), &render::CreateCookedTextureOnLane);
        !posted) {
        (void)inspectors_.TryPopBack();
        (void)lane_.Retire(handle.Value());
        return Result<uint32>::Failure(posted.Error());
    }

    return appended;
}

void ScreenHost::AddEngineTextures() noexcept {
    for (uint32 index = 1; index < InspectorViewCount; ++index) {
        InspectorView view = static_cast<InspectorView>(index);
        if (view == InspectorView::CubeArray && !device_.Caps().features.textureCubeArray) {
            continue;
        }

        MemoryPlatformTexture memory(allocator_);
        render::CookedTextureIssue issue = render::CookedTextureIssue::None;
        auto built = memory.Build(EngineSpec(view), &EngineTexel, &view);
        auto added = built ? AddTexture(EngineTextureNames[index], memory.Data(),
                                        &MemoryPlatformTexture::ReadBulk, &memory, false, &issue)
                           : Result<uint32>::Failure(built.Error());
        if (!added) {
            Log::Warning(LogSandboxScreen,
                         "Engine texture {Name} could not be uploaded: {Error} ({Issue})",
                         StringView(EngineTextureNames[index]), ErrorCodeName(added.Error()),
                         render::CookedTextureIssueName(issue));
            continue;
        }

        engineEntries_[index] = added.Value();
    }
}

bool ScreenHost::IsInspectorStep(const input::InputState& input) noexcept {
    constexpr uint32 FirstGamepad = 0;
    return input.WasPressed(input::Key::Period) || input.WasPressed(input::Key::Comma) ||
           input.WasPressed(FirstGamepad, input::GamepadButton::DPadRight) ||
           input.WasPressed(FirstGamepad, input::GamepadButton::DPadLeft);
}

void ScreenHost::HandleInspectorInput(const input::InputState& input) noexcept {
    constexpr input::Key ViewKeys[InspectorViewCount] = {
        input::Key::Digit0, input::Key::Digit1, input::Key::Digit2, input::Key::Digit3,
        input::Key::Digit4, input::Key::Digit5, input::Key::Digit6};
    constexpr uint32 FirstGamepad = 0;
    uint32 entry = selected_;
    uint32 layer = inspectorLayer_;
    uint32 mip = inspectorMip_;
    for (uint32 index = 0; index < InspectorViewCount; ++index) {
        if (input.WasPressed(ViewKeys[index])) {
            entry = EngineEntry(static_cast<InspectorView>(index));
            layer = 0;
            mip = 0;
        }
    }

    const uint32 count = InspectorEntryCount();
    if (count != 0 && (input.WasPressed(input::Key::Period) ||
                       input.WasPressed(FirstGamepad, input::GamepadButton::DPadRight))) {
        entry = entry >= count ? 0 : (entry + 1 == count ? NoInspectorEntry : entry + 1);
        layer = 0;
        mip = 0;
    }

    if (count != 0 && (input.WasPressed(input::Key::Comma) ||
                       input.WasPressed(FirstGamepad, input::GamepadButton::DPadLeft))) {
        entry = entry >= count ? count - 1 : (entry == 0 ? NoInspectorEntry : entry - 1);
        layer = 0;
        mip = 0;
    }

    if ((input.WasPressed(input::Key::LeftBracket) ||
         input.WasPressed(FirstGamepad, input::GamepadButton::LeftShoulder)) &&
        layer != 0) {
        --layer;
    }

    if (input.WasPressed(input::Key::RightBracket) ||
        input.WasPressed(FirstGamepad, input::GamepadButton::RightShoulder)) {
        ++layer;
    }

    if (input.WasPressed(input::Key::Minus) && mip != 0) {
        --mip;
    }

    if (input.WasPressed(input::Key::Equals)) {
        ++mip;
    }

    if (overlay_ && input.WasPressed(input::Key::F1)) {
        overlayVisible_ = !overlayVisible_;
        Log::Info(LogSandboxScreen, "Screen overlay {State}", overlayVisible_ ? "on" : "off");
    }

    if (entry != selected_ || layer != inspectorLayer_ || mip != inspectorMip_) {
        SetInspectorEntry(entry, layer, mip);
        if (selected_ < inspectors_.Size()) {
            Log::Info(LogSandboxScreen, "Texture inspector {Name} layer {Layer} mip {Mip}",
                      StringView(inspectors_[selected_].name), inspectorLayer_, inspectorMip_);
        } else {
            Log::Info(LogSandboxScreen, "Texture inspector off (scene)");
        }
    }
}

void ScreenHost::Resize(uint32 width, uint32 height) noexcept {
    if (!started_ || width == 0 || height == 0) {
        return;
    }

    width_ = width;
    height_ = height;
    // 표면 작업이다. 프레임 함수도 장면 pass 전에 packet 크기로 다시 맞춘다(18.5절 9항).
    if (!surface_.IsNull()) {
        (void)ui_.ResizeWindowSurface(surface_, width, height);
    }
}

void ScreenHost::ReleaseSurface() noexcept {
    if (!started_ || surfaceLost_) {
        return;
    }

    surfaceLost_ = true;
    // 창 표면 파괴가 그 창의 프레임을 모두 처리한 뒤 스왑체인을 Retire한다. 이어 장치 대기가 그
    // 표면을 쓰는 GPU 일과 회수를 끝낸다(5.3절 예외 1).
    auto destroyed =
        surface_.IsNull() ? Result<void>::Success() : ui_.DestroyWindowSurface(surface_);
    surface_ = {};
    // 파괴 대기가 실패해도(대기 상한) 장치 대기는 게시한다(뒤에 처리된 파괴의 GPU 일까지 끝낸다).
    auto released = lane_.PostSurfaceAndWait(SurfaceReleaseWait{}, &WaitSurfaceRelease);
    if (!destroyed) {
        released = Move(destroyed);
    }

    if (!released) {
        Log::Error(LogSandboxScreen, "The swap chain could not be released: {Error}",
                   ErrorCodeName(released.Error()));
    }
}

void ScreenHost::RecreateSurface(platform::Window& window) noexcept {
    if (!started_ || !surfaceLost_) {
        return;
    }

    if (window.Width() == 0 || window.Height() == 0) {
        return;
    }

    if (CreateWindowSurface(window)) {
        surfaceLost_ = false;
    }
}

void ScreenHost::SetVerticalSync(bool enabled) noexcept {
    if (verticalSync_ == enabled) {
        return;
    }

    verticalSync_ = enabled;
    if (started_ && !surfaceLost_ && window_ != nullptr) {
        ReleaseSurface();
        RecreateSurface(*window_);
    }
}

void ScreenHost::SetTripleBuffer(bool enabled) noexcept {
    if (tripleBuffer_ == enabled) {
        return;
    }

    tripleBuffer_ = enabled;
    if (started_ && !surfaceLost_ && window_ != nullptr) {
        ReleaseSurface();
        RecreateSurface(*window_);
    }
}

void ScreenHost::SetFramesInFlight(uint32 count) noexcept {
    framesInFlight_ = math::Clamp(count, render::MinFrameSlots, render::MaxFrameSlots);
    if (!started_) {
        return;
    }

    if (auto set = lane_.SetFramesInFlight(framesInFlight_); !set) {
        Log::Error(LogSandboxScreen, "The number of frames in flight could not change: {Error}",
                   ErrorCodeName(set.Error()));
    }
}

Result<void> ScreenHost::CreateWindowSurface(platform::Window& window) noexcept {
    const platform::NativeWindowHandle native = window.NativeHandle();
    ui::UiWindowSurfaceDesc desc;
    desc.nativeWindow = native.window;
    desc.nativeInstance = native.instance;
    desc.width = window.Width();
    desc.height = window.Height();
    // 게임 창은 장치 스왑체인 기본(수직 동기화)이다(UI 창 표면 기본은 에디터 창 값이라 끔).
    desc.vsync = verticalSync_;
    desc.tripleBuffer = tripleBuffer_;
    auto created = ui_.CreateWindowSurface(desc);
    if (!created) {
        Log::Error(LogSandboxScreen,
                   "The window surface could not be created ({Width}x{Height}): "
                   "{Error}",
                   desc.width, desc.height, ErrorCodeName(created.Error()));
        return Result<void>::Failure(created.Error());
    }

    surface_ = created.Value();
    width_ = desc.width;
    height_ = desc.height;
    return Result<void>::Success();
}

PlayerSceneView ScreenHost::PlayerViewOf(const ScreenView& view) const noexcept {
    PlayerSceneView player;
    player.viewProjection = Mat4d::Translation(Vec3d() - view.origin) * view.relativeWorldToClip;
    player.origin = view.origin;
    player.rectSize = Vec2(static_cast<float>(width_), static_cast<float>(height_));
    // 게임 UI가 없으면 커서를 가릴 것이 없다.
    player.cursorOverWorld = gameViewport_ == nullptr || gameViewport_->IsCursorOverWorld();
    return player;
}

void ScreenHost::ShareSceneView(GameInstanceClient* client, const ScreenView* view) noexcept {
    if (client == nullptr) {
        return;
    }

    // 첫 플레이어가 화면 전체를 본다. 플레이어가 없으면 넣을 곳이 없다.
    (void)client->WithInstance([this, view](GameInstance& instance) noexcept {
        const ObjectHandle first = instance.LocalPlayerAt(0);
        (void)(view != nullptr ? instance.SetLocalPlayerView(first, PlayerViewOf(*view))
                               : instance.ClearLocalPlayerView(first));
        return true;
    });
}

void ScreenHost::ShowGameDebugTexts(GameInstanceClient* client, const ScreenView& view) noexcept {
    const SharedPtr<ui::TextShaper> shaper =
        fonts_ != nullptr ? fonts_->Shaper() : SharedPtr<ui::TextShaper>{};
    ui::WorldWidgetPlayerView player;
    static_cast<PlayerSceneView&>(player) = PlayerViewOf(view);
    Result<void> shown = Result<void>::Success();
    // 게임 장면을 그리지 않는 프레임에는 시점이 없다.
    const bool drawsScene = scenes_ != nullptr;
    const auto show = [&](World* world) noexcept {
        auto* const widgets =
            world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
        if (widgets != nullptr && drawsScene) {
            shown = widgets->SetPlayerView(0, player);
        } else if (widgets != nullptr) {
            widgets->ClearPlayerView(0);
        }

        // 시점을 정하지 못했으면 앞 프레임의 글자를 지운다.
        auto drawn =
            ui::ShowDebugTexts(shown ? world : nullptr, *gameViewport_, shaper, debugFont_);
        if (shown) {
            shown = Move(drawn);
        }
    };
    const auto showCurrent = [&show](GameInstance& instance) noexcept {
        show(instance.CurrentWorld());
        return true;
    };
    const bool reached = client != nullptr && client->WithInstance(showCurrent).IsOk();
    if (!reached) {
        show(nullptr);
    }

    if (!shown && !debugTextsWarned_) {
        Log::Warning(LogSandboxScreen, "Some debug text could not be drawn: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    debugTextsWarned_ = !shown;
}

ui::WorldWidgetSubsystem* ScreenHost::FindWorldWidgets(GameInstanceClient* client) noexcept {
    ui::WorldWidgetSubsystem* found = nullptr;
    if (client != nullptr) {
        (void)client->WithInstance([&found](GameInstance& instance) noexcept {
            World* const world = instance.CurrentWorld();
            found = world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
            return true;
        });
    }

    return found;
}

Result<void> ScreenHost::PlaceWorldWidgets(ui::WorldWidgetSubsystem& widgets) noexcept {
    // World가 바뀌면 새 World의 것은 아직 붙지 않았다. 앞 World의 것은 World가 끝날 때 떨어진다.
    if (widgets.Renderer() == nullptr) {
        if (auto attached = widgets.AttachRenderer(ui_); !attached) {
            return attached;
        }
    }

    if (widgets.Viewport() == nullptr) {
        if (auto attached = widgets.AttachViewport(*gameViewport_); !attached) {
            return attached;
        }
    }

    auto placed = widgets.PlaceScreenWidgets();
    return placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
}

Result<ui::UiFramePacket>
ScreenHost::RecordWorldWidgets(FrameArena& arena, ui::WorldWidgetSubsystem& widgets) noexcept {
    auto buffer = ui_.AcquireDrawBuffer();
    if (!buffer) {
        return Result<ui::UiFramePacket>::Failure(buffer.Error());
    }

    // 위젯 하나의 실패는 Draw가 그 위젯만 빼고 알린다.
    auto drawn = widgets.Draw(submitted_, *buffer.Value());
    auto closed = drawn ? buffer.Value()->AddSurfaces() : Result<void>::Failure(drawn.Error());
    auto packet = closed ? ui_.RecordWindows(arena, *buffer.Value())
                         : Result<ui::UiFramePacket>::Failure(closed.Error());
    ui_.ReleaseDrawBuffer(*buffer.Value());
    // 그렸다고 적힌 타깃이 렌더 lane에 가지 못했다. 다음 프레임에 다시 그린다.
    if (!packet) {
        widgets.InvalidateSurfaces();
    }

    return packet;
}

void ScreenHost::ReleaseWorldWidgets(GameInstanceClient& client) noexcept {
    if (ui::WorldWidgetSubsystem* const widgets = FindWorldWidgets(&client)) {
        widgets->DetachViewport();
        widgets->DetachRenderer();
        widgets->ReleaseElements();
    }
}

Result<void> ScreenHost::PrepareGameViewport(GameInstanceClient* client,
                                             const ScreenView& view) noexcept {
    if (width_ != gameViewportWidth_ || height_ != gameViewportHeight_) {
        if (auto resized =
                gameViewport_->Resize(width_, height_, GameViewportDpiScale(width_, height_));
            !resized) {
            return resized;
        }

        gameViewportWidth_ = width_;
        gameViewportHeight_ = height_;
    }

    // UG1은 Sandbox 입력을 UI로 보내지 않는다(51.5절). 입력 라우팅이 생기면(UG2) BeginFrame은
    // 그 앞으로 옮긴다.
    // 글꼴 갱신 실패는 그 프레임의 새 글리프만 빠지고 다음 프레임이 다시 시도하므로 UI는 그대로
    // 그린다.
    if (fonts_ != nullptr) {
        ui::WorldWidgetSubsystem* const widgets = FindWorldWidgets(client);
        const ui::GameFontService::Changes changes = fonts_->BeginFrame();
        fontError_ = changes.error;
        worldTextStale_ |= changes.shaping;
        worldGlyphsStale_ |= changes.glyphs;
        if (changes.shaping) {
            gameViewport_->App().InvalidateTextShaping();
        }

        if (changes.glyphs) {
            gameViewport_->InvalidateSurfaces();
        }

        if (widgets != nullptr) {
            if (worldTextStale_) {
                widgets->InvalidateTextShaping();
            }

            if (worldGlyphsStale_) {
                widgets->InvalidateSurfaces();
            }

            worldTextStale_ = false;
            worldGlyphsStale_ = false;
        }
    }

    gameViewport_->BeginFrame();
    ShowGameDebugTexts(client, view);
    return Result<void>::Success();
}

Result<void> ScreenHost::RecordGameViewport(ui::UiDrawBuffer& buffer) noexcept {
    return gameViewport_->Record(surface_, buffer);
}

void ScreenHost::UploadFonts(ui::WorldWidgetSubsystem* widgets) noexcept {
    if (fonts_ == nullptr) {
        return;
    }

    const uint64 beforeUpload = ui_.TextureContentRevision();
    auto uploaded = fonts_->Upload();
    // 올리지 못한 글리프가 빠진 채 캡처한 표면을 다음 프레임에 다시 그린다.
    if (!uploaded) {
        fontError_ = uploaded.Error();
        gameViewport_->InvalidateSurfaces();
        if (widgets != nullptr) {
            widgets->InvalidateSurfaces();
        }
    }

    gameViewport_->AdvanceTextureContentSeen(beforeUpload);
    if (widgets != nullptr) {
        widgets->AdvanceTextureContentSeen(beforeUpload);
    }

    const bool failed = fontError_ != ErrorCode::None;
    if (failed && !fontsWarned_) {
        Log::Warning(LogSandboxScreen, "The game UI fonts were not updated in a frame: {Error}",
                     ErrorCodeName(fontError_));
    }

    fontsWarned_ = failed;
}

Result<ui::UiFramePacket> ScreenHost::RecordUi(FrameArena& arena, bool overlay,
                                               GameInstanceClient* client, const ScreenView& view,
                                               ui::UiFramePacket& surfaces) noexcept {
    OverlayState state;
    const uint32 count = InspectorEntryCount();
    if (selected_ < count) {
        const InspectorTexture& texture = inspectors_[selected_].texture;
        const uint32 mips = texture.mips != 0 ? texture.mips : 1;
        const uint32 layers = InspectorLayerCount(texture, inspectorMip_);
        state.entry = static_cast<float>(selected_ + 1) / static_cast<float>(count);
        state.mip = static_cast<float>(inspectorMip_ + 1) / static_cast<float>(mips);
        state.layer =
            static_cast<float>(inspectorLayer_ + 1) / static_cast<float>(layers != 0 ? layers : 1);
    }

    // 월드 위젯이 먼저다: 화면 UI와 buffer를 나누어 쓰고, 새 글리프는 둘을 기록한 뒤 함께 올린다.
    ui::WorldWidgetSubsystem* widgets = nullptr;
    Result<void> viewport = Result<void>::Success();
    if (gameViewport_ != nullptr) {
        viewport = PrepareGameViewport(client, view);
        // 장면을 그리지 않는 실행에는 월드 위젯을 보일 곳이 없다.
        widgets = viewport && scenes_ != nullptr ? FindWorldWidgets(client) : nullptr;
    }

    if (widgets != nullptr) {
        auto placed = PlaceWorldWidgets(*widgets);
        auto recorded = RecordWorldWidgets(arena, *widgets);
        const ErrorCode error = placed ? recorded.Error() : placed.Error();
        if (recorded) {
            surfaces = Move(recorded.Value());
        }

        if (error != ErrorCode::None && !worldWidgetsWarned_) {
            Log::Warning(LogSandboxScreen, "The world widgets were left out of a frame: {Error}",
                         ErrorCodeName(error));
        }

        worldWidgetsWarned_ = error != ErrorCode::None;
    }

    auto buffer = ui_.AcquireDrawBuffer();
    if (!buffer) {
        return Result<ui::UiFramePacket>::Failure(buffer.Error());
    }

    // HUD가 먼저, 상태 패널이 그 위다(같은 창 대상 둘 — 렌더러가 순서대로 겹쳐 그린다).
    if (gameViewport_ != nullptr) {
        if (viewport) {
            viewport = RecordGameViewport(*buffer.Value());
        }

        // 기록하며 새로 래스터한 글리프를 이 프레임을 그리기 전에 올린다.
        UploadFonts(widgets);
        // 실패가 이어지는 동안 한 번만 알린다. 그린 프레임이 오면 다음 실패를 다시 알린다.
        if (!viewport && !gameViewportWarned_) {
            Log::Warning(LogSandboxScreen, "The game viewport UI was left out of a frame: {Error}",
                         ErrorCodeName(viewport.Error()));
        }

        gameViewportWarned_ = !viewport;
    }

    auto added = overlay ? overlay_->Record(state, surface_, width_, height_, *buffer.Value())
                         : Result<void>::Success();
    auto packet = added ? ui_.RecordWindows(arena, *buffer.Value())
                        : Result<ui::UiFramePacket>::Failure(added.Error());
    ui_.ReleaseDrawBuffer(*buffer.Value());
    // 그리지 못한 프레임의 보관 표면은 비어 있다. 다음 프레임에 다시 그린다.
    if (!packet && gameViewport_ != nullptr) {
        gameViewport_->InvalidateSurfaces();
    }

    return packet;
}

Result<void> ScreenHost::RequestCapture() noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    capture_ = handle.Value();
    return lane_.PostResource(CaptureCreate{capture_, width_, height_}, &CreateCapture);
}

Result<void> ScreenHost::RequestGeneratedCapture() noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    generatedCapture_ = handle.Value();
    return lane_.PostResource(CaptureCreate{generatedCapture_, width_, height_}, &CreateCapture);
}

void ScreenHost::BlockFrames() noexcept {
    if (started_) {
        lane_.BlockFrames();
    }
}

Result<void> ScreenHost::FinishFrames() noexcept {
    if (!started_) {
        return Result<void>::Success();
    }

    lane_.BlockFrames();
    return lane_.WaitFramesIdle();
}

Result<void> ScreenHost::WaitFramesIdle() noexcept {
    if (!started_) {
        return Result<void>::Success();
    }

    if (auto idle = lane_.WaitFramesIdle(); !idle) {
        return idle;
    }

    // 프레임이 멈췄다 — Renderer 장면 도우미를 닫는다(그 Retire는 다음 DrainRetires가 끝낸다).
    if (auto posted = lane_.PostResource(ScenesClose{}, &CloseScenesOnLane); !posted) {
        return posted;
    }

    auto marker = lane_.PostMarker();
    return marker ? lane_.WaitMarker(marker.Value()) : Result<void>::Failure(marker.Error());
}

Result<uint64> ScreenHost::DrainRetires() noexcept {
    if (!started_) {
        return Result<uint64>::Success(0);
    }

    // 실행 파일이 예약한 handle을 놓는다(엔진 최종 GC가 에셋을 파괴해 생기는 Retire와 같은 자리).
    if (!pendingRetired_) {
        pendingRetired_ = true;
        if (!pending_.IsNull()) {
            (void)lane_.Retire(pending_);
        }

        if (!capture_.IsNull()) {
            (void)lane_.Retire(capture_);
        }

        if (!generatedCapture_.IsNull()) {
            (void)lane_.Retire(generatedCapture_);
        }
    }

    if (!inspectorsRetired_) {
        inspectorsRetired_ = true;
        for (const InspectorEntry& entry : inspectors_) {
            // 캐시 handle은 캐시 Shutdown(엔진 종료 hook BeginShutdown)이 Retire했다.
            if (!entry.texture.handle.IsNull() && !entry.cacheOwned) {
                (void)lane_.Retire(entry.texture.handle);
            }
        }
    }

    return lane_.DrainRetires();
}

Result<void> ScreenHost::CloseResources() noexcept {
    return started_ ? lane_.CloseResources() : Result<void>::Success();
}

Result<void> ScreenHost::Stop() noexcept {
    if (!started_) {
        return Result<void>::Success();
    }

    // 마지막 프레임들의 GPU 시간까지 trace에 쓴다. 버린 구간이 있으면 pass별 통계가 치우치므로
    // 알린다(Docs/Design/RenderBase 13절).
    notices_.Clear();
    if (lane_.Notices().TakeAll(notices_)) {
        renderer_.GpuTimes().Consume(notices_.View());
    }

    const render::GpuTraceStats times = renderer_.GpuTimes().Stats();
    if (times.invalid != 0) {
        Log::Warning(LogSandboxScreen,
                     "GPU trace lost {Invalid} scopes and frames ({Scopes} scopes and {Frames} "
                     "frames were recorded); the per-pass GPU times are incomplete",
                     times.invalid, times.scopesRecorded, times.framesRecorded);
    }

    auto stopped = lane_.Stop();
    started_ = false;
    return stopped;
}

} // namespace sandbox::screen
