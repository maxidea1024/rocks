#pragma once

#include "ScreenDebugView.h"
#include "ScreenOverlay.h"
#include "ScreenRenderer.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/PlayerSceneView.h>
#include <Graphics/Device.h>
#include <Graphics/VulkanExtensionRequests.h>
#include <Input/InputState.h>
#include <PlatformWindow/Window.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/ViewDesc.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiRender/LaneUiRenderer.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks {

class GameInstanceClient;
class GameViewportUi;

namespace ui {

class GameFontService;
class WorldWidgetSubsystem;

} // namespace ui

} // namespace rocks

// Sandbox 엔진 창 렌더 경로의 게임 lane 쪽이다(Docs/Design/RenderBase 18.5절 1·2·9항 —
// SM1·SM2·UT5). 장치와 렌더 lane을 묶고, 엔진 프레임 끝에 첫 LocalPlayer의 카메라와 Sandbox
// 장면으로 프레임 packet을 만들어 넘긴다. 창 스왑체인은 UI 창 표면이다(LaneUiRenderer로 만들고
// 크기를 바꾼다). 게임 viewport UI(GameViewportUi — HUD, Docs/Design/UiToolkit 51.5절)와 상태
// 패널(ScreenOverlay)을 같은 UI 프레임에 이 순서로 담는다. 엔진 종료
// hook 다섯을 lane 종료 단계에 잇는다(5.5절).
//
// 사용 예(창 모드 엔진 호스트):
//   auto device = screen::CreateScreenDevice(allocator, screen::ScreenBackend::D3D12,
//                                            screen::ScreenValidation::Off);
//   screen::ScreenHost host(allocator, *device.Value(), shaders::Host(),
//                           render::RendererStartupSettingsFromCVars());
//   host.EnableOverlay();
//   if (host.Start(window, render::RenderLaneMode::Thread, pump)) { ... }
//   // EngineLoopHooks: EndFrame → host.SubmitFrame(client), BeginShutdown → host.BlockFrames() ...
//   // 엔진 Shutdown 뒤 host 파괴 → 장치 파괴 → 창 파괴
namespace sandbox::screen {

using namespace rocks;

// 장치 backend다(명령줄 --graphics=). Auto는 D3D12 → Vulkan → OpenGL ES 순으로 만들 수 있는 첫
// 장치다(이 플랫폼에 없는 backend는 생성이 Unsupported로 끝난다 — 플랫폼 분기를 두지 않는다).
enum class ScreenBackend : uint8 {
    Auto,
    D3D12,
    // D3D12의 소프트웨어 장치(WARP)다. 아주 느리지만 GPU가 못 하는 기능(광선 추적)도 그린다.
    D3D12Warp,
    D3D11,
    Vulkan,
    OpenGL,
    Metal
};

// --graphics= 값(auto·d3d12·d3d12-warp·d3d11·vulkan·opengl·metal)을 푼다. 모르는 이름이면 false다.
bool ParseScreenBackend(StringView text, ScreenBackend& backend) noexcept;

const char* ScreenBackendName(ScreenBackend backend) noexcept;

// 시험용 장면 카메라 경로다(`--camera-path` — Docs/Design/Renderer 29.9절 RS6d3). 카메라는 제출
// 프레임 번호로 정한다(시간과 무관). None은 플레이어 카메라 그대로다.
enum class ScreenCameraPath : uint8 {
    None,
    // yaw += ScreenPathRotateDegrees·프레임이다.
    Rotate,
    // 위치 += (0, ScreenPathFastStep, 0)·프레임이다.
    Fast,
    // ScreenPathCutFrame 전에는 yaw + ScreenPathCutYaw, 그 뒤 플레이어 카메라이고 그 프레임 view가
    // cut이다.
    Cut,
    // 늘 플레이어 카메라이고 ScreenPathCutFrame 프레임 view가 cut이다(Cut의 비교 기준).
    CutReference,
    // 오른쪽으로 ScreenPathSweepYaw만큼 돌면서 +X로 ScreenPathSweepDistance만큼 나아갔다가
    // 되돌아오는 일을 ScreenPathSweepFrames 프레임 동안 되풀이한다. 그 뒤로는 플레이어 카메라다.
    // 명령줄 이름은 없고 `--texture-streaming-sweep`이 쓴다(Docs/Design/TextureStreaming 5.10.7절).
    Sweep
};

// 카메라 경로 값이다(29.9절 RS6d3): rotate yaw 0.5°·프레임(60프레임 30° — 큰 카메라 이동 75°
// 미만), fast 25 cm·프레임(UE +Y), cut 프레임 56과 그 전 yaw 차이 60°(큰 카메라 이동 75° 미만이라
// ViewDesc::cut만 history를 버린다 — cut이 무시되면 잔상 시험이 실패한다)다. cut이 장면 view에
// 들어가면 ScreenPathCutLog로 시작하는 Info 한 줄을 남긴다(월드 화면 시험이 그 줄을 요구한다 —
// 장면 준비가 cut 프레임보다 늦으면 시험이 공허하게 통과하지 않고 실패한다).
inline constexpr double ScreenPathRotateDegrees = 0.5;
inline constexpr double ScreenPathFastStep = 25.0;
inline constexpr uint64 ScreenPathCutFrame = 56;
inline constexpr double ScreenPathCutYaw = 60.0;
// 한 번 갔다 오는 프레임 수와, 모두 네 번 도는 동안의 프레임 수다. 거리는 cm다.
inline constexpr uint64 ScreenPathSweepPeriod = 120;
inline constexpr uint64 ScreenPathSweepFrames = 4 * ScreenPathSweepPeriod;
inline constexpr double ScreenPathSweepYaw = 180.0;
inline constexpr double ScreenPathSweepDistance = 150.0;
inline constexpr char ScreenPathCutLog[] = "Camera path cut applied";

// --camera-path 값(rotate·fast·cut·cut-reference)을 푼다. 모르는 이름이면 false다.
bool ParseScreenCameraPath(StringView text, ScreenCameraPath& path) noexcept;

// 화면 장치의 API 검증이다.
enum class ScreenValidation : uint8 {
    Off,
    // API 검증 계층(`--graphics-validation`)이다.
    Api,
    // 검증 계층에 D3D12의 GPU 기반 검증을 더한다(`--gpu-validation`, 아주 느리다). 다른
    // backend는 Api와 같다.
    Gpu
};

// 장치를 만든다(Auto는 위 순서로 시도). 실패는 Warning(생성 보고의 단계·원인)과 그 오류다.
// vulkanExtensions는 플러그인이 요청한 Vulkan 확장(호스트 서비스 — Renderer 50.7절 UP3a2, null이면
// 없음)이다.
Result<UniquePtr<graphics::Device>>
CreateScreenDevice(Allocator& allocator, ScreenBackend backend, ScreenValidation validation,
                   const graphics::VulkanExtensionRequests* vulkanExtensions = nullptr) noexcept;

// order(쿠킹 매니페스트의 graphicsBackends 순서 — ShaderSystem 16.1절 SSD48, 미리보기 backend는
// 빠진다 — Renderer 31.10절 RS8c2)로 만들 수 있는 첫
// 장치를 만든다. Metal 등 이 실행 파일이 만들지 않는 backend는 건너뛴다. 모두 실패하면 마지막 오류
// (없으면 Unsupported)다.
Result<UniquePtr<graphics::Device>> CreateScreenDeviceInOrder(
    Allocator& allocator, Span<const graphics::Backend> order, ScreenValidation validation,
    const graphics::VulkanExtensionRequests* vulkanExtensions = nullptr) noexcept;

// 엔진 셰이더를 열 원천(쿠킹 라이브러리 원천이나 공급자)이 있는가. 없으면(Release·Android) 렌더
// 경로를 시작하지 않는다(18.5절 1항).
bool CanOpenEngineShaders(const render::EngineShaderHost& host) noexcept;

// 카메라에서 만든 화면 view다(18.5절 2항). worldToClip은 카메라 상대 world(카메라 위치를 뺀
// 좌표) → clip이다.
struct ScreenView {
    Vec3d origin;
    Mat4d relativeWorldToClip = Mat4d::Identity();
    // view 회전 행렬식이 음수인가(거울 view — 모든 컬을 뒤집는다).
    bool mirrored = false;
};

// 카메라 결과와 화면 크기로 view를 만든다. 실패: 크기 0·FOV 범위 밖 InvalidArgument.
Result<ScreenView> MakeScreenView(const CameraView& camera, uint32 width, uint32 height) noexcept;

// Sandbox 장면 항목 하나다(월드 cm, 회전 없음).
struct SceneObject {
    render::BuiltinMesh mesh = render::BuiltinMesh::Cube;
    Vec3d location;
    Vec3d scale = Vec3d(1.0, 1.0, 1.0);
    // 선형 HDR 색(장면 색에 그대로 곱한다)이다.
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    render::BuiltinTexture builtin = render::BuiltinTexture::White2D;
    // true면 호스트가 예약한 Pending 텍스처 handle로 그린다(typed 대체 경로 — 6.2절).
    bool pendingTexture = false;
};

// Sandbox 기본 장면이다(정적 수명): 바닥 plane과 HDR 색 cube들. 카메라 원점에서 +X로 본다.
Span<const SceneObject> SandboxScene() noexcept;

// 장면의 가운데 cube 색(화면 가운데 픽셀 — self-test 기준)이다.
inline constexpr float SceneCenterColor[3] = {2.0f, 1.0f, 0.5f};
// 장면의 오른쪽 cube 색이다(과노출 흰색).
inline constexpr float SceneRightColor[3] = {8.0f, 8.0f, 8.0f};
// 오른쪽 cube 위치(y, cm)와 장면 cube의 x 거리다.
inline constexpr double SceneCubeDistance = 500.0;
inline constexpr double SceneRightOffset = 250.0;
// 배경(clear) 색이다(선형 HDR).
inline constexpr float SceneClearColor[3] = {0.05f, 0.08f, 0.12f};

// 표시 목록 항목 이름의 byte 상한이다(넘으면 자른다).
inline constexpr usize MaxInspectorNameBytes = 96;

// 표시 목록 항목의 업로드 상태다(렌더 lane 통지로 바뀐다).
enum class InspectorEntryState : uint8 {
    // 업로드를 게시했고 통지를 기다린다(그리면 typed 대체다).
    Pending,
    Ready,
    // 장치 생성이 실패했다(ResourceFailed).
    Failed,
    // CPU Availability — 올리지 않고 검정으로 대체한다.
    Placeholder
};

// 표시 목록 항목 하나다(18.5절 7항).
struct InspectorEntry {
    char name[MaxInspectorNameBytes] = {};
    InspectorTexture texture;
    InspectorEntryState state = InspectorEntryState::Pending;
    // 실패면 그 오류다.
    ErrorCode error = ErrorCode::None;
    // 텍스처 렌더 캐시의 handle이다(캐시가 Retire한다 — ScreenHost는 놓지 않는다, 18.5절 8항).
    bool cacheOwned = false;
};

// 쿠킹 swizzle이 Normal sampler type 계약(rg01 — Normalmap, AssetSystem 12.4.3절)인가.
bool IsNormalMapSwizzle(const graphics::ChannelSwizzle& swizzle) noexcept;

// 형식·쿠킹 swizzle의 표시 값(swizzle·표시 방식·성분 계열·정수 배율)을 out에 쓴다. float는 HDR이면
// 노출 + filmic, unorm·snorm은 그대로, 노멀 맵 swizzle(rg01)은 법선 복원 표시이고, 정수는 형식
// 최대값으로 나눈다(R8Uint 1/255).
void DescribeInspectorTexture(graphics::PixelFormat format, const graphics::ChannelSwizzle& swizzle,
                              InspectorTexture& out) noexcept;

class ScreenHost {
public:
    // device·host·upscalers는 이 객체보다 오래 산다(upscalers — 플러그인 업스케일러 공장 등록부,
    // null이면 엔진 FSR만). startup은 렌더러를 만들 때 한 번 정하는 설정이다(Renderer 53.1절 FU1 —
    // 엔진 실행은 RendererStartupSettingsFromCVars, 설정이 없는 화면 시험은 기본값을 준다).
    ScreenHost(Allocator& allocator, graphics::Device& device, const render::EngineShaderHost& host,
               const render::RendererStartupSettings& startup,
               const render::TemporalUpscalerRegistry* upscalers = nullptr,
               const render::PathTracingDenoiserRegistry* denoisers = nullptr) noexcept;
    // 시작했으면 Shutdown을 부른다(종료 hook이 이미 닫았으면 아무 일도 하지 않는다).
    ~ScreenHost() noexcept;
    ScreenHost(const ScreenHost&) = delete;
    ScreenHost& operator=(const ScreenHost&) = delete;

    // 상태 패널을 켠다(Start 전에 부른다 — 18.5절 9항). 켜면 Start가 패널을 만들고 프레임마다 UI
    // 프레임을 packet에 담는다. F1(HandleInspectorInput)이 보이기를 바꾼다.
    void EnableOverlay() noexcept {
        overlayEnabled_ = true;
    }

    // 시험용 장면 카메라 경로를 고른다(`--camera-path`). 다음에 제출하는 프레임부터 듣는다.
    void SetCameraPath(ScreenCameraPath path) noexcept {
        cameraPath_ = path;
    }

    // 장면 시계(카메라 경로와 view의 프레임 번호)를 내용이 처음 다 준비된 프레임을 0으로 센다(Start
    // 전에 부른다 — `--capture-after-scene-ready`, Docs/Design/Renderer 29.9절). 읽는 데 걸린
    // 프레임 수가 화면을 바꾸지 않는다. 부르지 않으면 제출한 프레임 번호다.
    void StartSceneClockWhenReady() noexcept {
        sceneClockWhenReady_ = true;
    }

    // 내용이 처음 다 준비된 뒤 제출한 프레임 수다. 그 프레임도 센다. 아직 준비되지 않았으면 0이다.
    uint64 ContentFrames() const noexcept {
        return contentFrames_;
    }

    // 장면이 읽는 것 없이 이어서 낸 프레임 수다(Docs/Design/SplashScreen 9.4절). 읽는 것이 생기거나
    // 프레임을 내지 못하면 0이다. 텍스처의 큰 mip은 세지 않는다: 카메라가 움직이면 늘 바뀐다.
    uint64 LoadFreeFrames() const noexcept {
        return loadFreeFrames_;
    }

    // 장면 시계를 다시 0부터 센다. 다음에 내용이 다 준비된 프레임이 첫 프레임이고, 그 프레임은
    // 노출과 시간 이력도 새로 시작한다. 준비된 뒤 설정을 바꿨다가 되돌린 화면을 처음부터 그
    // 설정이던 화면과 견줄 때 쓴다. 프레임 번호가 다르면 그림자와 반사의 표본 자리가 다르다.
    void RestartSceneClock() noexcept;

    // 장면이 쓰는 텍스처 캐시다. 장면을 그리지 않는 실행이면 null이다.
    TextureRenderCache* TextureCache() const noexcept {
        return cache_;
    }

    // world의 장면이 아직 기다리는 것이 있는지다: 메시·머티리얼·텍스처의 로드와 업로드, 보내지 않은
    // 인스턴스, 올라오는 구운 조명, 올리거나 내리는 중인 텍스처의 mip. 마지막으로 제출한 프레임의
    // 값이다. 장면이 없으면 참이다.
    bool IsSceneLoading(World& world) const noexcept;

    // 렌더 lane을 시작하고 창 표면(스왑체인)을 만든다. 창 표면 생성은 lane 시작(엔진 셰이더
    // 준비)까지 기다린다(펌프하며). pump는 대기 중 창 메시지를 펌프하는 hook이다(5.3절 — 창
    // 스레드가 게임 lane). 실패: lane 시작 오류(RenderLane::Start), 창 표면 생성 오류(lane 시작
    // 실패면 그 오류), 상태 패널 생성 오류. 실패해도 lane을 시작했으면 소멸자가 닫는다.
    Result<void> Start(platform::Window& window, render::RenderLaneMode mode,
                       render::RenderLanePump pump) noexcept;

    bool IsRunning() const noexcept {
        return started_ && !failed_;
    }

    // 게임 프레임이 입력을 읽기 바로 앞에서 부른다(Docs/Design/Renderer 57.7절). 프레임 생성을 쓰는
    // 창이면 앞 프레임이 화면에 나갈 때까지 기다린다. 그래야 읽은 입력이 렌더 lane에서 낡지 않는다.
    // 창 스레드가 게임 lane이므로 기다리는 동안 pump로 창 메시지를 처리하고, 1초가 지나면 그냥
    // 진행한다. 그 밖의 창은 기다리지 않는다. 입력을 읽는 시각도 여기서 적는다.
    //
    // 사용 예(엔진 루프의 PumpEvents 첫 부분):
    //   screen.BeginInput(LanePump());
    //   ... 창 메시지와 게임패드를 읽는다 ...
    void BeginInput(const render::RenderLanePump& pump) noexcept;
    // 프레임 packet을 만들어 넘긴다(엔진 EndFrame). 카메라가 없으면 기본 view(원점에서 +X)다.
    // lane 시작·프레임 실패는 Error 한 번을 남기고 이후 프레임을 보내지 않는다.
    void SubmitFrame(GameInstanceClient* client) noexcept;

    // 창 크기 변경·표면 소실·새 표면이다(PumpEvents).
    void Resize(uint32 width, uint32 height) noexcept;
    void ReleaseSurface() noexcept;
    void RecreateSurface(platform::Window& window) noexcept;

    // 화면이 모니터의 갱신을 기다리는가다(기본 참).
    bool VerticalSync() const noexcept {
        return verticalSync_;
    }

    // 수직 동기화를 바꾼다. 창 표면을 다시 만든다(지금까지 낸 프레임이 끝나기를 기다린다). Start
    // 전이거나 표면이 없으면 다음에 만드는 표면부터 적용된다.
    void SetVerticalSync(bool enabled) noexcept;

    // 창의 버퍼가 셋인가다(기본 참, 거짓이면 둘이다). Vulkan은 이 값과 상관없이 셋을 요청한다.
    bool TripleBuffer() const noexcept {
        return tripleBuffer_;
    }

    // 버퍼 수를 바꾼다. 창 표면을 다시 만드는 규칙은 SetVerticalSync와 같다.
    void SetTripleBuffer(bool enabled) noexcept;

    // GPU가 아직 끝내지 않은 프레임을 몇 개까지 두는가다(기본 2).
    uint32 FramesInFlight() const noexcept {
        return framesInFlight_;
    }

    // 그 수를 2나 3으로 바꾼다. 다음 프레임부터 적용되고 창 표면은 그대로다. 범위 밖이면 가까운
    // 값으로 맞춘다.
    void SetFramesInFlight(uint32 count) noexcept;

    // 마지막으로 낸 프레임에서 장면을 그린 크기다. 장면이 없었으면 0이다.
    IntVec2 SceneRenderSize() const noexcept {
        return sceneRenderSize_;
    }

    IntVec2 OutputSize() const noexcept {
        return IntVec2(static_cast<int32>(width_), static_cast<int32>(height_));
    }

    // 다음 SubmitFrame부터 마지막 pass 뒤 스왑체인 내용(UI 포함)을 capture 텍스처에 복사한다
    // (self-test). 크기는 지금 창 크기다(복사는 같은 크기여야 한다 — 창 크기가 바뀌면 복사를
    // 건너뛴다). 실패: lane 시작 전 NotReady, handle 예약·게시 실패.
    Result<void> RequestCapture() noexcept;
    // RequestCapture 뒤에 부르면 생성 프레임도 담는다(ScreenRenderer::GeneratedPixels). 프레임
    // 생성을 쓰지 않는 창에서는 담기는 것이 없다. 실패는 RequestCapture와 같다.
    Result<void> RequestGeneratedCapture() noexcept;

    // 엔진 절차 텍스처 표시를 고른다(18.5절 6항 — None은 장면). 층·mip은 그 텍스처 범위로
    // 자른다. 장치가 못 만든 텍스처(cube 배열 능력 없음)면 장면이다.
    void SetInspector(InspectorView view, uint32 layer, uint32 mip) noexcept;

    // 표시 목록 항목을 고른다(index가 범위 밖이면 장면). 층·mip은 그 텍스처 범위로 자른다.
    void SetInspectorEntry(uint32 index, uint32 layer, uint32 mip) noexcept;

    // 고른 항목 index다(장면이면 NoInspectorEntry).
    uint32 SelectedEntry() const noexcept {
        return selected_;
    }

    static constexpr uint32 NoInspectorEntry = NumericLimits<uint32>::Max();

    // 쿠킹 텍스처 데이터를 올리고 표시 목록 끝에 더한다(18.5절 7항 — 패키지 공개 뒤 게임 lane).
    // cpuPlaceholder면 올리지 않고 검정 대체 항목만 더한다(CPU Availability). 오류: lane 시작 전
    // NotReady, 변환(MakePlatformTextureSource)·검사(CheckCookedTexture)의 오류 — issue가 원인,
    // handle 예약·게시 실패. 실패하면 목록을 바꾸지 않는다.
    Result<uint32> AddTexture(StringView name, const TexturePlatformData& data,
                              PlatformBulkReader reader, void* context, bool cpuPlaceholder,
                              render::CookedTextureIssue* issue = nullptr) noexcept;

    // 텍스처 렌더 캐시 항목을 표시 목록 끝에 더한다(18.5절 8항 — 쿠킹 텍스처 에셋). handle은 캐시
    // 것이라 ScreenHost가 Retire하지 않는다. 상태는 info.state에서 온다(Uploading → Pending, Ready,
    // handle 있는 Failed, CpuPlaceholder → 검정 대체). 오류: lane 시작 전 NotReady, Loading·handle
    // 없는 Failed InvalidArgument, 할당 실패.
    Result<uint32> AddCachedTexture(StringView name, const TextureRenderInfo& info) noexcept;

    // 게임 viewport UI를 붙인다(null이면 뗀다 — Docs/Design/UiToolkit 51.5절 "Sandbox HUD").
    // SubmitFrame이 창 크기·UE 기본 DPI 배율(GameViewportDpiScale)이 바뀌면 Resize하고
    // BeginFrame 뒤 창 대상으로 Record해 상태 패널보다 먼저 그린다(상태 패널이 꺼져도 그린다).
    // 기록 실패는 Warning 한 번과 그 프레임 HUD 빠짐이다. viewport는 붙어 있는 동안 산다(엔진
    // Shutdown 전에 뗀다). 게임 lane 전용이다.
    //
    // 사용 예:
    //   screenHost->AttachGameViewport(&viewport);
    //   ... engine.Run() ...
    //   screenHost->AttachGameViewport(nullptr);
    void AttachGameViewport(GameViewportUi* viewport) noexcept {
        gameViewport_ = viewport;
        gameViewportWidth_ = 0;
        gameViewportHeight_ = 0;
    }

    // 게임 viewport UI의 글꼴 서비스를 붙인다(null이면 뗀다 — Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.07-Uh3Design.ko.md UH3e4). 게임 viewport를 기록하는 프레임마다 기록
    // 앞뒤로 BeginFrame·Upload를 부르고, 바뀐 것을 화면과 월드 위젯에 알린다. debugFont는 디버그
    // 글자의 글꼴이다(EngineFontStyle의 Small). fonts는 붙어 있는 동안 산다. 게임 lane 전용이다.
    void AttachFonts(ui::GameFontService* fonts, const ui::FontStyle& debugFont = {}) noexcept {
        fonts_ = fonts;
        debugFont_ = debugFont;
    }

    // 붙인 글꼴 서비스가 아직 읽는 글꼴 에셋이 있는지다. 글꼴이 없으면 거짓이다.
    bool IsLoadingFonts() const noexcept;

    // 지금 게임 World의 월드 위젯을 화면과 렌더러에서 떼고 Element를 놓는다. 마지막 프레임 뒤, 글꼴
    // 서비스와 게임 viewport를 부수기 전에 부른다(Element가 셰이퍼를 쓴다). 그 뒤로는 SubmitFrame을
    // 부르지 않는다.
    void ReleaseWorldWidgets(GameInstanceClient& client) noexcept;

    // 게임 lane UI 렌더러다(UI 에셋 해석기 UiAssetBrushes가 텍스처를 잇는다 — Docs/Design/
    // UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4c). 이 객체가 사는 동안 유효하다.
    ui::LaneUiRenderer& UiRenderer() noexcept {
        return ui_;
    }

    // 렌더 통지를 함께 받을 텍스처 렌더 캐시를 붙인다(null이면 뗀다). ProcessNotices가 거둔 통지를
    // 캐시에도 넘긴다(통지 큐 소비자는 하나 — RenderBase 5.2절). cache는 붙어 있는 동안 산다.
    void AttachTextureCache(TextureRenderCache* cache) noexcept {
        cache_ = cache;
    }

    // 게임 월드 렌더 장면 연결과 그 자원 캐시를 붙인다(Docs/Design/Renderer 23.7절 RS0b4d —
    // null이면 뗀다). SubmitFrame이 프레임마다 캐시를 올리고 장면 packet을 만들어 화면 프레임에
    // 싣고 제출 결과를 Commit한다. view는 플레이어 카메라다. 둘은 붙어 있는 동안 산다.
    void AttachRenderScenes(RenderSceneConnection* connection, RenderSceneCaches* caches) noexcept {
        scenes_ = connection;
        sceneCaches_ = caches;
    }

    // HUD만 그린다(시험 인자 `--hud-only` — Docs/Design/UiToolkit/51-Ut5Completion/
    // 51.10-Ug6Design.ko.md UG6b 2항): 화면 물체를 싣지 않고 바탕은 불투명 검정이다. 장면 연결은
    // 붙이지 않고(호스트 몫) 붙은 자원 캐시만 프레임마다 올린다(HUD 에셋 해석기가 쓴다).
    void SetHudOnly(bool hudOnly) noexcept {
        hudOnly_ = hudOnly;
    }

    // 검사를 거치지 않은 업로드 값을 그대로 게시하고 항목을 더한다(self-test 음성 — 장치 생성
    // 실패의 ResourceFailed 경로). upload.handle은 이 함수가 예약해 채운다.
    Result<uint32> AddUnchecked(StringView name, render::CookedTextureUpload&& upload,
                                const InspectorTexture& texture) noexcept;

    uint32 InspectorEntryCount() const noexcept {
        return static_cast<uint32>(inspectors_.Size());
    }

    const InspectorEntry& InspectorEntryAt(uint32 index) const noexcept {
        return inspectors_[index];
    }

    // 엔진 절차 텍스처의 항목 index다(만들지 않았으면 NoInspectorEntry).
    uint32 EngineEntry(InspectorView view) const noexcept;

    // 아직 통지를 기다리는 업로드 수다(ProcessNotices가 줄인다).
    uint32 PendingUploads() const noexcept;

    // 렌더 lane 통지를 거둬 항목 상태를 바꾼다(SubmitFrame이 프레임마다 부른다).
    void ProcessNotices() noexcept;

    // 다음 프레임부터 capture를 남길 자리다(0–MaxCaptureSlots−1, self-test).
    void SetCaptureSlot(uint32 slot) noexcept {
        captureSlot_ = slot < MaxCaptureSlots ? slot : 0;
    }

    // 호스트 입력으로 표시를 바꾼다(숫자 0 장면, 1–6 엔진 절차 텍스처, `,`·`.`·패드 D-pad 좌우
    // 목록 이전·다음, `[`·`]`·패드 어깨 버튼 층, `-`·`=` mip, F1 상태 패널 켜고 끄기).
    void HandleInspectorInput(const input::InputState& input) noexcept;
    // 이번 프레임의 입력이 표시 목록을 앞뒤로 넘기는가다(쉼표·마침표, 첫 게임패드의 좌우 방향
    // 단추).
    static bool IsInspectorStep(const input::InputState& input) noexcept;

    // 다음 프레임부터 장면을 그리는 view의 종류다. editorView면 편집 view라 편집 표시(고른 물체,
    // 지형의 편집 표시)가 보인다(Docs/Design/Renderer 39.5b절). mode는 편집 보기 모드다(42절).
    // 처음은 게임 view와 Lit이다.
    //
    // 사용 예(표시의 색을 그대로 본다):
    //   frame.screen.SetSceneView(true, render::RenderViewMode::Unlit);
    void SetSceneView(bool editorView, render::RenderViewMode mode) noexcept {
        editorView_ = editorView;
        viewMode_ = mode;
    }

    // 다음 프레임부터 볼륨 라이트맵의 표본을 구로 보인다(ViewDesc::showVolumeLightmapSamples —
    // Docs/Design/Ignis 14.19.5절). 처음은 끈 상태다.
    void SetVolumeLightmapSamplesVisible(bool isVisible) noexcept {
        volumeLightmapSamples_ = isVisible;
    }

    // 마지막으로 넘긴 장면 프레임의 플레이어 카메라다(넘기기 전에는 기본값).
    const CameraView& SceneCamera() const noexcept {
        return sceneCamera_;
    }

    // 창 표면의 크기(픽셀)다. capture도 이 크기다(RequestCapture 뒤 창 크기가 그대로면).
    uint32 Width() const noexcept {
        return width_;
    }

    uint32 Height() const noexcept {
        return height_;
    }

    // 노출 배율이다(tone map, 기본 1).
    void SetExposureScale(float scale) noexcept {
        tonemap_.exposure[0] = scale;
    }

    // --- 종료(엔진 종료 hook, 5.5절) ---
    void BlockFrames() noexcept;

    // 새 프레임을 막고 이미 낸 프레임이 렌더 lane에서 끝나기를 기다린다. 프레임 packet은 메시·
    // 머티리얼 캐시의 메모리를 빌리므로, 엔진 종료 hook은 캐시를 놓기 전에 이것을 부른다. 여러 번
    // 불러도 된다. 오류는 lane 실패다.
    Result<void> FinishFrames() noexcept;
    Result<void> WaitFramesIdle() noexcept;
    Result<uint64> DrainRetires() noexcept;
    Result<void> CloseResources() noexcept;
    Result<void> Stop() noexcept;

    render::RenderLane& Lane() noexcept {
        return lane_;
    }

    // 장치다(업로드 검사의 능력 값 — Start 뒤 렌더 lane이 소유하므로 게임 lane은 능력 질의만 한다).
    graphics::Device& Device() noexcept {
        return device_;
    }

    const ScreenRenderer& Renderer() const noexcept {
        return renderer_;
    }

    // capture하는 프레임을 path에 이어 쓴다(ScreenRenderer::OpenVideo). RequestCapture 전에 부른다.
    Result<void> OpenVideo(const char* path) noexcept {
        auto opened = renderer_.OpenVideo(path);
        hasVideo_ = opened.IsOk();
        return opened;
    }

    // OpenVideo가 성공했는가다. 갈무리를 스스로 요청하는 쇼케이스가 영상을 시작할 때를 정한다.
    bool HasVideo() const noexcept {
        return hasVideo_;
    }

    uint64 FramesSubmitted() const noexcept {
        return submitted_;
    }

    // 장면 대신 렌더러의 중간 결과를 보인다. Radia와 거리장은 GI가 Radia가 아니어도 그 view의
    // 거리장과 surface cache를 만든다. 게임 lane 전용이다.
    void SetDebugView(const ScreenDebugView& view) noexcept {
        debugView_ = view;
    }

    const ScreenDebugView& DebugView() const noexcept {
        return debugView_;
    }

    // 머티리얼을 기다리는 지형이나 지형 편집 표시가 없이 그린 마지막 프레임이 몇 번째로 넘긴
    // 것인지다(없으면 0). 렌더 lane이 뒤따라오므로 FramesSubmitted보다 작을 수 있다.
    uint64 LastCompleteTerrainFrame() const noexcept {
        return renderer_.LastCompleteTerrainFrame();
    }

    // 그중 지형이 하나라도 보인 마지막 프레임이 몇 번째로 넘긴 것인지다(없으면 0).
    uint64 LastDrawnTerrainFrame() const noexcept {
        return renderer_.LastDrawnTerrainFrame();
    }

private:
    ScreenDebugView debugView_;
    bool hasVideo_ = false;
    graphics::Device& device_;
    // 렌더 lane과 창 표면보다 오래 산다(표시 스레드가 표를 돌려준다).
    graphics::PacedFrameGate displayGate_;
    ScreenRenderer renderer_;
    render::RenderLane lane_;
    // 게임 lane UI 렌더러다(창 표면·상태 패널 프레임 — lane보다 먼저 부서진다).
    ui::LaneUiRenderer ui_;
    ui::UiWindowSurfaceId surface_;
    UniquePtr<ScreenOverlay> overlay_;
    // 붙인 게임 viewport UI와 마지막으로 맞춘 크기다(AttachGameViewport).
    GameViewportUi* gameViewport_ = nullptr;
    ui::GameFontService* fonts_ = nullptr;
    ui::FontStyle debugFont_{};
    uint32 gameViewportWidth_ = 0;
    uint32 gameViewportHeight_ = 0;
    platform::Window* window_ = nullptr;
    render::TonemapConstants tonemap_;
    // 엔진 절차 텍스처를 만들어 목록 앞에 둔다(Start).
    void AddEngineTextures() noexcept;
    // 창 크기로 창 표면을 만들어 surface_와 크기를 정한다.
    Result<void> CreateWindowSurface(platform::Window& window) noexcept;
    // 게임 viewport UI와 상태 패널(overlay가 참일 때)의 UI 프레임을 그 프레임 arena에 만든다.
    // surfaces에는 장면이 읽을 월드 위젯 표면을 넣는다(없으면 빈다). 화면 UI가 실패해도 유효하다.
    Result<ui::UiFramePacket> RecordUi(FrameArena& arena, bool overlay, GameInstanceClient* client,
                                       const ScreenView& view,
                                       ui::UiFramePacket& surfaces) noexcept;
    // 게임 viewport UI를 지금 창 크기로 맞추고, 글꼴을 진행하고, 시점과 화면에 놓을 것을 정한다.
    Result<void> PrepareGameViewport(GameInstanceClient* client, const ScreenView& view) noexcept;
    // 준비한 게임 viewport UI를 창 대상으로 buffer에 더한다.
    Result<void> RecordGameViewport(ui::UiDrawBuffer& buffer) noexcept;
    // 기록하며 새로 래스터한 글리프를 올리고 이번 프레임의 글꼴 실패를 알린다(이어지는 동안 한 번).
    // widgets는 이번 프레임에 그린 월드 위젯 목록이다(없으면 null).
    void UploadFonts(ui::WorldWidgetSubsystem* widgets) noexcept;
    // 지금 게임 World의 월드 위젯 목록이다(World나 Subsystem이 없으면 null). 이번 프레임 안에서만
    // 쓴다.
    static ui::WorldWidgetSubsystem* FindWorldWidgets(GameInstanceClient* client) noexcept;
    // 월드 위젯을 이 렌더러와 게임 화면에 잇고(이미 이었으면 그대로) 화면 공간 위젯을 놓는다
    // (Docs/Design/UiToolkit 53.11.7절 UH6e4). 오류: 잇기·놓기의 오류.
    Result<void> PlaceWorldWidgets(ui::WorldWidgetSubsystem& widgets) noexcept;
    // 다시 그릴 월드 위젯을 표면만 있는 packet으로 만든다. 그릴 것이 없으면 빈 packet이다. 화면
    // UI의 buffer를 빌리기 전에 부른다.
    Result<ui::UiFramePacket> RecordWorldWidgets(FrameArena& arena,
                                                 ui::WorldWidgetSubsystem& widgets) noexcept;
    // view로 그린 화면을 보는 첫 플레이어의 시점이다.
    PlayerSceneView PlayerViewOf(const ScreenView& view) const noexcept;
    // 첫 플레이어의 PlayerController에 시점을 준다(Docs/Design/TouchInput.ko.md 5.5절). 게임 장면을
    // 그리지 않으면 null이다.
    void ShareSceneView(GameInstanceClient* client, const ScreenView* view) noexcept;
    // 첫 플레이어의 시점을 view로 정하고 게임 World의 디버그 글자를 게임 viewport에 보인다(없으면
    // 지운다 — Docs/Design/EngineRuntime 45.3절).
    void ShowGameDebugTexts(GameInstanceClient* client, const ScreenView& view) noexcept;
    Result<uint32> AppendEntry(StringView name, const InspectorTexture& texture,
                               InspectorEntryState state) noexcept;

    // 장면 view 공급(이번 프레임 카메라 — RenderSceneViewSource)이다.
    static uint32 SceneViewOf(void* user, World& world, Span<render::ViewDesc> out) noexcept;
    // 창의 HDR 출력을 설정 render.hdr.*에 맞춘다(Renderer 51.8.17절 — 장면이 있을 때 프레임마다).
    void UpdateHdrOutput() noexcept;
    // world의 장면 내용(메시·머티리얼·텍스처)이 아직 준비되는 중이거나 이번에 처음 다 준비됐는가다
    // (Docs/Design/Renderer 51.4.1절). 참인 프레임은 노출과 시간 이력을 새로 시작한다.
    // SceneViewOf가 프레임마다 한 번 부른다.
    bool SceneContentStarting(World& world) noexcept;
    // 카메라 경로와 view의 프레임 번호다(StartSceneClockWhenReady).
    uint64 SceneFrame() const noexcept {
        return sceneClockWhenReady_ ? contentFrames_ : submitted_;
    }

    // 프로젝트 기본값·카메라 위치의 볼륨·카메라 층을 섞어 view 후처리에 싣는다(SceneViewOf가
    // 부른다).
    void ApplyPostProcess(World& world, render::ViewDesc& out) noexcept;

    Allocator& allocator_;
    TextureRenderCache* cache_ = nullptr;
    RenderSceneConnection* scenes_ = nullptr;
    RenderSceneCaches* sceneCaches_ = nullptr;
    CameraView sceneCamera_;
    render::ViewFade sceneFade_;
    // 카메라의 거리 배율(ViewDesc::lodDistanceFactor)이다.
    double sceneLodDistanceFactor_ = 1.0;
    // 내용 준비를 보고 있는 장면이다(장면이 바뀌면 처음부터 다시 본다).
    render::RenderSceneId contentScene_{};
    // 그 장면의 내용이 처음 다 준비됐다.
    bool contentReady_ = false;
    // 준비됐을 때 그릴 내용이 있었다(없었으면 뒤에 시작한 로드가 첫 내용이다). 참이 되면 이
    // 장면에서는 뒤의 로드가 이력을 다시 시작하지 않는다.
    bool contentDrawn_ = false;
    // 이 장면이 로드를 한 번이라도 기다렸다.
    bool contentLoadSeen_ = false;
    // 이번 프레임에 처음 준비됐다(제출이 실패하면 다음 프레임이 다시 첫 프레임이다).
    bool contentReadyThisFrame_ = false;
    // ContentFrames와 StartSceneClockWhenReady의 값이다.
    uint64 contentFrames_ = 0;
    // LoadFreeFrames의 값과, 이번 프레임의 장면이 읽는 것 없이 만들어졌는지다.
    uint64 loadFreeFrames_ = 0;
    bool loadFreeThisFrame_ = false;
    bool sceneClockWhenReady_ = false;
    // 이번 프레임 카메라 쪽 후처리 층이다(CameraDirector 값을 가리킨다 — 프레임 안에서만 쓴다).
    Array<PostProcessLayer> scenePostLayers_;
    ScreenCameraPath cameraPath_ = ScreenCameraPath::None;
    // 장면 view의 종류다(SetSceneView).
    bool editorView_ = false;
    render::RenderViewMode viewMode_ = render::RenderViewMode::Lit;
    bool volumeLightmapSamples_ = false;
    // HUD만 그리는가다(SetHudOnly).
    bool hudOnly_ = false;
    // HUD만 그릴 때 바꾼 새 판이다(다음 프레임에 옛 판을 놓는다).
    RenderResourceSwap hudSwap_;
    // 이번 장면 view가 앞 프레임과 이어지지 않는가다(SceneViewOf가 ViewDesc::cut에 준다). 카메라
    // 경로의 cut과 게임 카메라의 cut(CameraView::cameraCut)이다.
    bool sceneCut_ = false;
    // 그중 카메라 경로의 cut인가다(ScreenPathCutLog).
    bool scenePathCut_ = false;
    bool scenesWarned_ = false;
    // render.screen_percentage가 범위 밖이라 100%로 그렸다고 알렸다(값이 바뀌면 다시 알린다).
    float screenPercentageWarned_ = 0.0f;
    // 품질 모드 비율을 못 얻어 화면 비율로 그렸다고 알린 (방식 << 8 | 모드)다(0xFFFFFFFF은 알림
    // 없음, 50.5절 4).
    uint32 upscalerQualityWarned_ = NumericLimits<uint32>::Max();
    // 후처리 볼륨 혼합 실패(오류 코드 — 없으면 None)와 카메라에 걸린 볼륨 수다. 값이 바뀔 때만
    // 다시 알린다(Docs/Design/EngineRuntime 28.4.1절).
    ErrorCode postVolumeError_ = ErrorCode::None;
    uint32 postVolumeCount_ = 0;
    render::RenderHandle pending_;
    render::RenderHandle capture_;
    render::RenderHandle generatedCapture_;
    // 이번 게임 프레임이 입력을 읽기 시작한 시각(ns)이다. 0이면 재지 않는다.
    uint64 inputTime_ = 0;
    Array<InspectorEntry> inspectors_;
    Array<render::RenderNotice> notices_;
    uint32 engineEntries_[InspectorViewCount];
    uint32 selected_ = NoInspectorEntry;
    uint32 inspectorLayer_ = 0;
    uint32 inspectorMip_ = 0;
    uint32 captureSlot_ = 0;
    IntVec2 sceneRenderSize_{};
    bool verticalSync_ = graphics::SwapChainDesc{}.vsync;
    bool tripleBuffer_ = true;
    uint32 framesInFlight_ = render::DefaultFrameSlots;
    uint32 width_ = 0;
    uint32 height_ = 0;
    uint64 submitted_ = 0;
    bool started_ = false;
    bool failed_ = false;
    bool surfaceLost_ = false;
    bool pendingRetired_ = false;
    bool inspectorsRetired_ = false;
    bool overlayEnabled_ = false;
    bool overlayVisible_ = true;
    // 상태 패널을 빼고 보낸 프레임의 Warning을 이미 남겼다.
    bool overlayWarned_ = false;
    // 게임 viewport UI를 빼고 보낸 프레임의 Warning을 이미 남겼다.
    bool gameViewportWarned_ = false;
    // 디버그 글자의 실패가 이어지는 동안 한 번만 알린다.
    bool debugTextsWarned_ = false;
    // 월드 위젯의 실패가 이어지는 동안 한 번만 알린다.
    bool worldWidgetsWarned_ = false;
    // 월드 위젯에 아직 전하지 못한 글꼴 변화다(World를 얻지 못한 프레임에 바뀌었다).
    bool worldTextStale_ = false;
    bool worldGlyphsStale_ = false;
    // 이번 프레임의 글꼴 갱신 결과다.
    ErrorCode fontError_ = ErrorCode::None;
    bool hdrOutputWarned_ = false;
    // 게임 UI 글꼴 갱신 실패의 Warning을 이미 남겼다(성공한 프레임이 오면 되돌린다).
    bool fontsWarned_ = false;
};

} // namespace sandbox::screen
