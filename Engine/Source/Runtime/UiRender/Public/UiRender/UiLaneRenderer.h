#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Graphics/PacedFrameGate.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <RenderGraph/RenderTargetPasses.h>
#include <UiCore/Rendering/ColorVision.h>
#include <UiRender/DrawBatchRenderer.h>
#include <UiRender/UiFramePacket.h>
#include <UiRender/UiHdrComposite.h>
#include <UiRender/UiMaterialPass.h>
#include <UiRender/UiMaterialTable.h>

namespace rocks::ui {

class UiScenePassContext;

namespace detail {

struct UiMaterialBinding;
struct UiMaterialGpuCache;
struct UiMaterialGpuState;
struct UiMaterialPipeline;
struct UiMaterialReport;

} // namespace detail

} // namespace rocks::ui

namespace rocks::render {

class BuiltinResources;
class EngineRenderResources;
class ShaderSet;

} // namespace rocks::render

namespace rocks::ui {

// 머티리얼 GPU 캐시와 로그 기록의 수다(Docs/Design/UiToolkit 41.15절 b7b2 1항 — 시험·self-test
// 판정). 열지 않았거나 닫힌 렌더러는 모두 0·거짓이다.
struct UiMaterialDiagnostics {
    // 머티리얼 id마다의 GPU 상태(상수 버퍼·텍스처 handle) 수다. 표에 없는 id는 다음 프레임 정리가
    // 놓는다.
    usize gpuStates = 0;
    // 파이프라인 수(실패로 기억한 것 포함)와 그 가운데 실패로 기억한 수다. 키는 (묶음, 모양,
    // 블렌드, 대상 종류, 형식)이다.
    usize pipelines = 0;
    usize failedPipelines = 0;
    // noise 시스템 텍스처 slot이 있는(LUT Noise를 쓰는) 파이프라인 수다(41.17절 — 실패 제외).
    usize noisePipelines = 0;
    // 로그를 남긴 id 수다(모르는 id Warning·tint Error·장치 텍스처 풀기 실패 Error — id마다 한 번).
    usize unknownReports = 0;
    usize tintReports = 0;
    usize unresolvedReports = 0;
    // Project 셰이더 집합 없음 Warning(렌더러 전체 한 줄)을 남겼다.
    bool noProjectReported = false;
    // Project 셰이더 집합(UI 머티리얼 묶음)을 열었다.
    bool projectSet = false;
};

// 창에 장면과 UI를 따로 그릴 때의 층이다(Docs/Design/Renderer 51.8.17절). 그래프 하나 안에서만
// 쓴다. 호스트가 scene을 채워 AddPasses에 주면 UI가 ui에 쌓이고, AddWindowComposite가 합친다.
struct UiWindowLayers {
    // 장면 층이다: 창 크기, 선형 sRGB 원색, 1.0 = paper white(렌더러의 표시 색 그대로).
    render::GraphTexture scene{};
    // 앞 프레임과 이번 프레임 가운데의 장면 층이다(render::FrameGeneration의 결과 — scene과 같은
    // 크기와 뜻). Paced 창에서만 쓴다. 비어 있으면 그린 프레임만 나간다. UI는 두 프레임에 같은 층을
    // 합친다.
    render::GraphTexture generated{};
    // UI 층이다. 첫 AddPasses가 만든다. 호스트는 비워 둔다.
    render::GraphTexture ui{};
    // 화면 갈무리 대상이다(창 크기 RGBA8Unorm 렌더 타깃, sRGB로 부호화한 값을 담는다). 있으면
    // SDR로 합친 그림도 쓴다. HDR 스왑체인은 갈무리 형식과 달라 복사하지 못한다.
    render::GraphTexture capture{};
    // 생성 프레임의 갈무리 대상이다(capture와 같은 형식). generated가 비어 있으면 쓰지 않는다.
    render::GraphTexture generatedCapture{};
};

// 창이 지금 어떻게 나오는가다.
struct UiWindowOutput {
    graphics::SwapChainColorSpace colorSpace = graphics::SwapChainColorSpace::Srgb;
    // 창이 놓인 화면이다. HDR로 나오는 창에서만 뜻이 있다.
    graphics::SwapChainDisplay display{};

    bool IsHdr() const noexcept {
        return colorSpace != graphics::SwapChainColorSpace::Srgb;
    }
};

// UI 프레임을 RenderGraph pass로 기록하는 Render lane 쪽 렌더러다(Docs/Design/UiToolkit 18.4절,
// UE FSlateRHIRenderer의 render thread 부분). 렌더 lane 처리기가 소유하고, 장치는 그 lane에서만
// 만진다. 게임 lane 쪽 짝은 LaneUiRenderer다.
//
// - 그리기 대상마다 그래프 하나를 만들어 실행한다(Render). 그래프가 그 창 스왑 체인의 마지막 pass
//   뒤에 한 번 present하고(RenderBase 8절 "스왑체인 공유 설계"), 한 대상의 실패는 다른 대상을 막지
//   않는다.
// - 대상 하나 안의 순서: 표면·장면 pass(packet 순서 — 안쪽부터) → 대상 pass.
// - 다른 처리기(Sandbox ScreenRenderer 등)는 AddPasses로 자기 그래프에 UI pass를 더한다.
//
// 사용 예(UI 전용 처리기):
//   Result<void> OnLaneStart(render::RenderLaneContext& context) noexcept override {
//       ...엔진 셰이더 집합을 연다...
//       return ui.Open(context.Device(), *resources.Shaders(), PixelFormat::RGBA8Unorm);
//   }
//   void OnLaneStop(render::RenderLaneContext& context) noexcept override {
//       ui.Close(context.Device());
//   }
//   // 프레임 함수는 LaneUiRenderer가 게시한다(packet.Renderer()->Render(context, packet)).
class ROCKS_UIRENDER_API UiLaneRenderer {
public:
    // AddTargetBatch 한 번이 만드는 파이프라인 수의 한도다. 나머지는 다음 프레임에 만든다.
    static constexpr uint32 TargetPipelinesPerCall = 4;

    struct Stats {
        uint64 graphsExecuted = 0;
        uint64 targetsFailed = 0;
        // 기록한 UI pass 수다(흐림 지점에서 나눈 구간 pass를 하나씩 센다 — 18.9절 1).
        uint64 passesRecorded = 0;
        // 넣은 배경 흐림 Dual Kawase 사슬 수다(흐림 명령 하나에 하나 — 18.9절 3).
        uint64 blurChains = 0;
        // 넣은 표면 흐림 pass 수다(모양 그림자 마스크 — 45.6절 5항).
        uint64 surfaceBlurs = 0;
        // 원본 표면을 그래프에 들이지 못해(타깃 생성 중) 건너뛴 표면 흐림 pass 수다.
        uint64 surfaceBlursSkipped = 0;
        uint64 commandsSkipped = 0;
        // 머티리얼 명령을 미리 풀 때 고른 결과의 수다(41.11절 b3b 12항): 자기·대체 머티리얼, tint
        // 단색, 기다림. 기록 중 clip이 비거나 샘플러 묶기가 실패해 그리지 않은 명령도 든다(그린
        // 수가 아니다). 장치 텍스처를 풀지 못한 명령은 commandsSkipped로 센다.
        uint64 materialDraws = 0;
        uint64 materialTints = 0;
        uint64 materialWaits = 0;
        // stencil에 쓴 회전 clip zone 목록 수다(목록이 바뀔 때마다 하나 — Docs/Design/UiToolkit
        // 45.7절 SH-F4b).
        uint64 clipZoneLists = 0;
        // 깊이·stencil 형식이나 stencil 파이프라인이 없어 그리지 않은 회전 clip 명령 수다.
        uint64 clipZoneCommandsSkipped = 0;
        // 회전 clip이 있어 중간 텍스처에 그린 뒤 스왑 체인으로 옮긴 창 프레임 수다.
        uint64 windowStencilFrames = 0;
        // 색각 pass를 넣은 창 프레임 수다.
        uint64 colorVisionFrames = 0;
        // 장면 층과 UI 층을 합친 창 프레임 수와, 배경 흐림 앞에서 두 층을 합친 횟수다.
        uint64 windowComposites = 0;
        uint64 backdropComposites = 0;
        // 생성 프레임을 합성한 횟수다.
        uint64 generatedComposites = 0;
        // 실행한 그래프가 연 장치 기록(제출) 수의 합이다(RenderGraph GraphStats::recordings — 장치
        // timestamp 칸은 기록마다 하나다, Docs/Design/UiToolkit 50.2절 "timestamp 칸").
        uint64 recordings = 0;
        // 값을 읽으려고 따로 그린 머티리얼 수다(ReadMaterialValues).
        uint64 materialReads = 0;
    };

    explicit UiLaneRenderer(Allocator& allocator) noexcept;
    ~UiLaneRenderer() noexcept;

    UiLaneRenderer(const UiLaneRenderer&) = delete;
    UiLaneRenderer& operator=(const UiLaneRenderer&) = delete;

    // 렌더 lane에서 연다: UI 파이프라인(format 색 대상), 텍스처 slot, 그래프 자원 풀. format은 창
    // 대상(스왑 체인)의 혼합 공간이다(Docs/Design/UiToolkit 53.8절 1항): RGBA8Unorm이면 감마 공간
    // (UE Slate — 백버퍼를 부호화된 값으로 그린다), RGBA8UnormSrgb이면 선형 공간이다. 보관 표면·
    // 오프스크린·장면 대상은 저마다 공간이 있으므로 파이프라인 묶음은 늘 감마·선형 둘을 만든다(둘
    // 다 만들어야 성공한다). 닫히거나
    // 다른 집합으로 다시 만들 때까지 shaders에 lease를 잡는다(ShaderSetSlot — 교체로 Retire되어도
    // 그 사이 파괴되지 않는다). project는 UI 머티리얼 묶음이 든 Project 셰이더 집합이다(없으면 null
    // — 머티리얼 명령은 tint 단색, Warning 한 줄, 41.11절 6항). 있으면 Close까지 lease를 잡는다.
    // 머티리얼 판정 문맥은 첫 AddPasses가 설치한다(렌더 handle 표가 필요하다 — 41.11절 b3b 1항).
    // builtins는 LUT Noise 머티리얼이 읽는 noise 시스템 텍스처의 원천인 내장 자원 팩이다(41.17절 —
    // 이 렌더러가 닫힐 때까지 산다). null이거나 준비 전이면 그런 머티리얼만 tint로 그리고 Error를
    // 한 번 남긴다.
    // 실패: format이 두 형식이 아니면 InvalidArgument, 셰이더 집합(project 포함)이 Ready가 아니거나
    // Retire되었으면 NotReady, UI 셰이더가 없으면 NotFound, 장치 오류는 그 오류.
    //
    // 사용 예(자기 그래프에 UI를 더하는 처리기):
    //   ui.Open(device, *resources.Shaders(), format, resources.ProjectShaders(),
    //           &resources.Builtins());
    Result<void> Open(graphics::Device& device, render::ShaderSet& shaders,
                      graphics::PixelFormat format, render::ShaderSet* project = nullptr,
                      const render::BuiltinResources* builtins = nullptr) noexcept;
    // resources의 지금 집합, Project 집합(ProjectShaders — 없으면 null), 내장 팩(Builtins)으로
    // 연다. 프레임마다(Render 맨 앞) resources.ApplyShaderUpdates를 불러 감시 재컴파일의 셰이더
    // 교체를 받고, 바뀌면 UI 파이프라인을 새 집합으로 다시 만든다(ShaderSystem 16.3절 SSD76 —
    // Docs/Design/UiToolkit 18.4절). 다시 만들지 못하면 옛 파이프라인으로 계속 그리고 그 집합은
    // 다음 교체까지 다시 시도하지 않는다. resources는 이 객체가 닫힐 때까지 산다. 교체를 스스로
    // 받는 처리기(자기 그래프에 AddPasses로 UI를 더하는 경우)는 ShaderSet 판 Open과 ReloadShaders를
    // 쓴다.
    Result<void> Open(graphics::Device& device, render::EngineRenderResources& resources,
                      graphics::PixelFormat format) noexcept;
    // shaders로 UI 파이프라인을 다시 만든다(셰이더 교체 뒤). 새 집합에 lease를 잡고 새 파이프라인을
    // 모두 만든 뒤에만 옛 것을 Retire하고 옛 집합의 lease를 놓는다 — 실패하면 옛 파이프라인·집합·
    // lease를 그대로 둔다. 같은 집합이면 아무 일도 없다. 실패: 닫혀 있거나 shaders가 Ready가
    // 아니거나 Retire되었으면 NotReady, 그 밖은 Open과 같다.
    Result<void> ReloadShaders(graphics::Device& device, render::ShaderSet& shaders) noexcept;
    // UI 머티리얼이 쓰는 Project 집합을 바꾼다(null이면 없앤다). 새 집합에 lease를 잡은 뒤 옛
    // lease를 놓고, 코드가 바뀐 머티리얼 파이프라인만 버린다. 다음 AddPasses가 모든 머티리얼을
    // 다시 판정하므로 묶음이 없어 기다리던 머티리얼도 그려진다. EngineRenderResources로 열었으면
    // Render가 프레임마다 부른다. 같은 집합이면 아무 일도 없다. 실패(그대로 둔다): 닫혀 있거나
    // project가 Ready가 아니면 NotReady.
    //
    // 사용 예(자기 그래프에 UI를 더하는 처리기):
    //   (void)ui.ReplaceProjectShaders(device, resources.ProjectShaders());
    Result<void> ReplaceProjectShaders(graphics::Device& device,
                                       render::ShaderSet* project) noexcept;
    // 렌더 lane에서 닫는다(파이프라인·배경 텍스처·풀·남은 창 표면·머티리얼 GPU 상태를 Retire하고
    // 머티리얼 판정 문맥을 지운다 — 행은 Wait(NoContext)가 된다).
    void Close(graphics::Device& device) noexcept;
    bool IsOpen() const noexcept;

    // packet의 대상마다 그래프 하나를 만들어 실행한다(기본 프레임 함수).
    void Render(render::RenderFrameContext& context, UiFramePacket& packet) noexcept;

    // Render가 짓는 그래프에 넘길 GPU 계측 장부다(null이면 GPU 구간을 기록하지 않는다 — 기본).
    // 장부가 있으면 그래프가 프레임마다 GpuTrace::BeginFrame·EndFrame과 pass마다 GPU 구간을
    // 기록한다(RenderGraph MakeRenderGraphDesc). 장부의 통지 Consume은 장부를 가진 쪽이 한다.
    // AddPasses로 남의 그래프에 UI를 더하는 경우는 그 그래프의 장부를 따른다(이 값은 쓰지 않는다).
    //
    // 사용 예(UiDemo --budget — lane 시작 전):
    //   render::GpuTrace gpu(allocator, {.markers = false, .timestamps = true});
    //   processor.Ui().SetGpuTrace(&gpu);
    //   lane.Start(config);
    //
    // 스레드: lane 시작 전이나 렌더 lane 작업 안에서 부른다(Render가 렌더 lane에서 읽는다).
    // 수명: 장부는 이 렌더러가 마지막 Render를 마칠 때까지(보통 lane 종료까지) 산다.
    void SetGpuTrace(render::GpuTrace* trace) noexcept;

    // target의 표면·장면 pass와 대상 pass를 graph에 더한다. 창 대상은 스왑 체인 pass다(같은 스왑
    // 체인의 pass들은 백버퍼 하나를 함께 쓰고, 그래프가 마지막 pass 뒤에 한 번 present한다 —
    // RenderBase 8절 "스왑체인 공유 설계"). windowLoad는 창 pass의 시작 동작이다: UI만 그리면
    // Clear(target.clear 색), 같은 그래프의 앞 pass(장면 tone map 등)가 그린 백버퍼 위에 UI를
    // 그리면 Load다. 그 스왑 체인의 첫 pass가 Load면 그래프가 거부한다. Load면 창 표면 크기가
    // target과 같아야 한다(앞 pass가 이미 그 백버퍼에 그렸으므로 여기서 크기를 바꾸지 않는다 —
    // 호출자가 장면 pass 전에 ResizeWindowSurface로 맞춘다). 실패: 모르는 창 표면 NotFound,
    // Load인데 크기가 다름 InvalidArgument, 그래프 선언 오류는 그 오류.
    //
    // 사용 예(장면 뒤 같은 창에 UI — Sandbox ScreenRenderer, UT5):
    //   ...장면 pass들이 SwapChainTarget(swapChain, GraphLoadAction::Clear, background)로 그린다...
    //   ui.AddPasses(graph, context, target, render::GraphLoadAction::Load);
    //
    // layers를 주면 창에 바로 그리지 않고 layers->ui에 쌓는다(windowLoad는 쓰지 않는다). 같은 창의
    // 대상이 여럿이면 순서대로 이어 그린다. 다 그린 뒤 AddWindowComposite를 부른다. HDR로 나오는
    // 창에 layers 없이 Load로 그리면 InvalidArgument다(스왑체인의 색 공간에서는 UI를 섞지 못한다).
    // layers 없이 Clear로 그리는 HDR 창은 이 함수가 층을 만들고 합친다.
    Result<void> AddPasses(render::RenderGraph& graph, render::RenderLaneContext& context,
                           UiFrameTarget& target,
                           render::GraphLoadAction windowLoad = render::GraphLoadAction::Clear,
                           UiWindowLayers* layers = nullptr) noexcept;

    // UI 묶음(텍스처 없는 명령 — 단색·둥근 상자)을 장면 대상에 이어 그리는 pass를 더한다(장면 기록
    // 함수가 표식·배경을 UI 셰이더로 그릴 때). 첫 pass면 장면 clear 색으로 지운다.
    Result<void> AddBatchToScene(UiScenePassContext& scene, const UiFrameBatch& batch) noexcept;

    // batch를 게임의 render target에 이어 그리는 pass를 더한다(Docs/Design/ScreenCanvas 7장,
    // LaneUiRenderer::RecordTargetPasses가 만든 요청이 부른다). 대상에는 선형 값을 쓴다. 첫 pass를
    // 더하기 전에 모두 확인하므로 NotReady면 그래프에 아무것도 더하지 않았다. 다음 프레임에 다시
    // 부른다. NotReady: 닫혀 있음, 텍스처나 머티리얼을 아직 올리는 중, 파이프라인을 만드는 중(한
    // 번에 TargetPipelinesPerCall개). 그 밖의 오류: 배경 흐림과 유리, 대상 자신을 읽는 명령은
    // InvalidArgument, 놓거나 만들지 못한 텍스처·머티리얼·파이프라인은 DependencyFailed.
    Result<void> AddTargetBatch(const render::RenderTargetPassContext& context,
                                const UiFrameBatch& batch) noexcept;

    // --- 창 표면(렌더 lane — LaneUiRenderer의 표면 작업이 부른다) ---

    Result<void> CreateWindowSurface(UiWindowSurfaceId id, const graphics::SwapChainDesc& desc,
                                     graphics::Device& device) noexcept;
    // 크기가 같으면 아무 일도 없다. 단, 앞서 크기·색 공간·표시 방식을 바꾸다 실패했으면 백버퍼가
    // 없을 수 있으므로 한 번 다시 만든다. 호스트가 프레임마다 부르므로 창이 계속 비지 않는다.
    Result<void> ResizeWindowSurface(UiWindowSurfaceId id, uint32 width, uint32 height,
                                     graphics::Device& device) noexcept;
    void DestroyWindowSurface(UiWindowSurfaceId id, graphics::Device& device) noexcept;
    // 창 표면의 스왑 체인이다(렌더 lane). 같은 창에 장면을 먼저 그리는 처리기가 자기 pass의
    // SwapChainTarget에 쓴다(Sandbox ScreenRenderer — 창 스왑 체인은 UI 창 표면이 가진다,
    // Docs/Design/RenderBase 18.5절 9항). 크기는 마지막 ResizeWindowSurface 값이다. 모르는 id는
    // 빈 handle이다. 돌려준 handle은 그 창 표면을 파괴하거나 Close할 때까지 유효하다.
    //
    // 사용 예(장면 pass를 선언하기 전):
    //   ui.ResizeWindowSurface(window, width, height, device);
    //   const graphics::SwapChainHandle swapChain = ui.WindowSwapChain(window);
    //   accesses.SwapChainTarget(swapChain, render::GraphLoadAction::Clear, clear);
    graphics::SwapChainHandle WindowSwapChain(UiWindowSurfaceId id) const noexcept;

    // --- HDR 창(UiLaneRendererHdr.cpp — Docs/Design/Renderer 51.8.17절) ---

    // 창을 HDR 화면에 내는 설정이다(렌더 lane — LaneUiRenderer::SetHdrOutput 작업). 다음
    // UpdateWindowOutput부터 걸린다.
    void SetHdrOutput(const UiHdrOutputSettings& settings) noexcept;
    const UiHdrOutputSettings& HdrOutput() const noexcept;
    // 창이 놓인 화면에 맞춰 스왑체인의 색 공간을 고르고 바꾼다. 화면은 처음, 크기를 바꾼 뒤,
    // 1초마다 다시 묻는다. 창이 HDR을 거절하면 Warning을 한 번 남기고 SDR로 둔다. 그 창에 첫 pass를
    // 선언하기 전에 부른다. AddPasses는 layers 없이 Clear로 그릴 때 스스로 부른다. 실패: 모르는 창
    // NotFound, 장치 오류.
    //
    // 사용 예(장면과 UI를 한 그래프에 그리는 처리기):
    //   auto colorSpace = ui.UpdateWindowOutput(window, device);
    //   if (colorSpace.Value() != graphics::SwapChainColorSpace::Srgb) {
    //       layers.scene = sceneLayer;   // 장면 pass들이 여기에 그린다
    //       ui.AddPasses(graph, context, target, render::GraphLoadAction::Clear, &layers);
    //       ui.AddWindowComposite(graph, device, window, layers);
    //   }
    Result<graphics::SwapChainColorSpace> UpdateWindowOutput(UiWindowSurfaceId id,
                                                             graphics::Device& device) noexcept;
    // layers의 두 층을 합쳐 창에 쓴다. Paced인 창이면 표시 텍스처를 빌려 쓰고(표시가 밀렸으면
    // 기다린다), FinishWindowFrame이 내보낸다. 색각 보정도 여기서 건다. UI를 그리지 못했으면
    // layers.ui가 비어 있어 장면만 나온다. SDR 창이면 0–1로 자른다. 실패: 모르는 창 NotFound, 층이
    // 하나도 없음 InvalidArgument, 파이프라인·그래프 오류.
    Result<void> AddWindowComposite(render::RenderGraph& graph, graphics::Device& device,
                                    UiWindowSurfaceId id, const UiWindowLayers& layers) noexcept;

    // --- 프레임 생성(UiLaneRendererPaced.cpp — Docs/Design/Renderer 57.7절) ---

    // 창을 내보내는 방식을 정하고 실제로 쓰는 방식을 돌려준다. 같은 방식이면 아무 일도 없다. 그
    // 프레임의 다른 함수보다 먼저 부른다. 장치나 셰이더가 Paced를 받지 않으면 Warning을 한 번
    // 남기고 Direct로 두며(이미 Paced인 창도 되돌린다), Direct를 다시 청하거나 UI 셰이더를 다시
    // 읽을 때까지 다시 해 보지 않는다. Paced인 창은 SDR이어도 층으로만 그린다(AddPasses에 layers를
    // 주거나 Clear로 그린다). 실패: 모르는 창 NotFound, 없는 값 InvalidArgument, Direct로 돌아가지
    // 못하면 장치 오류.
    //
    // 사용 예(처리기 프레임 함수):
    //   auto mode = ui.SetWindowPresentMode(window, device, wanted);
    //   auto colorSpace = ui.UpdateWindowOutput(window, device);
    //   ... 장면을 layers.scene에 그리고 AddPasses로 UI를 쌓는다 ...
    //   layers.generated = 생성 프레임의 장면 층;      // 없으면 비워 둔다
    //   ui.AddWindowComposite(graph, device, window, layers);
    //   ui.SetWindowInputTime(window, device, packet.inputTime);
    //   const bool executed = graph.Execute().IsOk();
    //   ui.FinishWindowFrame(window, device, executed, Move(packet.ticket));
    Result<graphics::SwapChainPresentMode>
    SetWindowPresentMode(UiWindowSurfaceId id, graphics::Device& device,
                         graphics::SwapChainPresentMode mode) noexcept;
    // 이번 프레임이 입력을 읽은 시각(ns, platform::MonotonicNanoseconds)이다. 그래프를 실행하기
    // 전에 부른다. 두 방식의 입력–표시 지연(Device::GetPresentStatistics)에 쓴다. 기록하지 않는
    // backend에서는 아무 일도 없다. 실패: 모르는 창 NotFound, 장치 오류.
    Result<void> SetWindowInputTime(UiWindowSurfaceId id, graphics::Device& device,
                                    uint64 inputTime) noexcept;
    // 창의 그래프를 실행한 뒤에 부른다. Paced면 두 그림을 표시 스레드에 넘기고, executed가 거짓이면
    // 버린다. ticket은 표시가 끝난 뒤(버렸으면 바로) 돌아간다. Direct면 ticket만 돌려준다. Render는
    // 스스로 부른다. 실패: 모르는 창 NotFound, 장치 오류(그 프레임은 나가지 않는다).
    Result<void> FinishWindowFrame(UiWindowSurfaceId id, graphics::Device& device, bool executed,
                                   graphics::PacedFrameTicket ticket = {}) noexcept;

    // 창의 화면을 다음 UpdateWindowOutput에서 바로 다시 묻게 한다. 거절도 잊는다.
    void RefreshWindowOutput(UiWindowSurfaceId id) noexcept;
    // 마지막 UpdateWindowOutput의 결과다(어느 스레드에서나). 게임 view가 자기 출력 설정을 맞추는 데
    // 쓴다. 모르는 창은 SDR이다.
    UiWindowOutput WindowOutput(UiWindowSurfaceId id) noexcept;

    // 표면 작업의 결과다(어느 스레드에서나). 게임 lane은 PostSurfaceAndWait 뒤에 읽는다. 읽으면
    // 지운다. 작업이 없었으면 None이다.
    ErrorCode TakeSurfaceResult(UiWindowSurfaceId id) noexcept;
    // 표면 작업을 게시하기 전에 결과 칸을 NotReady로 예약한다(게임 lane). 작업이 돌지 않았으면
    // TakeSurfaceResult가 NotReady다.
    Result<void> ReserveSurfaceResult(UiWindowSurfaceId id) noexcept;
    void StoreSurfaceResult(UiWindowSurfaceId id, ErrorCode error) noexcept;

    // --- 화면 읽기(렌더 lane — LaneUiRenderer의 읽기 작업이 부른다) ---

    // texture(렌더 타깃) 내용을 읽어 capture 번호로 보관한다. 장치 ReadPixels는 그때까지 제출한
    // 그리기의 GPU 완료를 기다린다. 실패도 번호로 보관한다.
    void Capture(uint64 capture, render::RenderHandle texture, uint32 width, uint32 height,
                 render::RenderLaneContext& context) noexcept;
    // 보관한 결과를 가져간다(어느 스레드에서나). 아직 없으면 NotReady, 읽기가 실패했으면 그 오류다.
    Result<void> TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept;
    // 읽기 결과를 capture 번호로 보관한다(렌더 lane — 다른 lane 작업이 읽은 화소를 게임 lane에
    // 돌려줄 때). error가 None이 아니면 실패로 보관한다.
    void StoreCapture(uint64 capture, Array<uint8>&& rgba, ErrorCode error) noexcept;

    // 머티리얼 표다(렌더 lane 전용 — 게임 lane LaneUiRenderer가 작업으로 채운다, 41.11절 b3a).
    // 판정 문맥은 연 뒤 첫 AddPasses가 설치한다(그 전에는 모두 Wait(NoContext)). 표는 lane 작업
    // 안에서만 바꾼다: 프레임 함수(Render·AddPasses와 그 그래프 실행 사이)에서 바꾸면 미리 푼 상수
    // 버퍼가 기록 전에 Retire되어 그 그리기가 빠진다(41.11절 b3b 2항).
    UiMaterialTable& Materials() noexcept;
    const UiMaterialTable& Materials() const noexcept;
    // 머티리얼 artifact 품질을 바꾼다(렌더 lane — LaneUiRenderer::SetMaterialQuality 작업).
    void SetMaterialQuality(material::MaterialQualityLevel quality) noexcept;
    material::MaterialQualityLevel MaterialQuality() const noexcept;

    // material을 uv 0–1인 사각형으로 width x height RGBA16F 대상에 그리고 비동기 readback을 건다
    // (UiLaneRendererValues.cpp — 렌더 lane, LaneUiRenderer::RequestMaterialValues 작업). 프레임
    // 함수 사이에서만 부른다. 돌려준 번호로 RenderLane::TakeReadback을 부른다. 검은 바탕에 창의
    // 블렌드 식으로 그리고 감마 부호화는 하지 않는다. 대체 머티리얼로 바꿔 그리지 않는다. 오류:
    // 닫혀 있으면 NotReady, 모르는 id NotFound, 크기 0 InvalidArgument, 그 머티리얼로 그리지
    // 못하면 DependencyFailed, 그래프·readback 오류는 그 오류.
    Result<uint64> ReadMaterialValues(render::RenderLaneContext& context, UiMaterialId material,
                                      uint32 width, uint32 height,
                                      const UiMaterialTime& time) noexcept;

    // 모든 창의 색각 보정·흉내를 정한다(렌더 lane — LaneUiRenderer::SetColorVision 작업). 다음
    // AddPasses부터 창 대상의 마지막 pass로 건다(Docs/Design/Renderer 51.8.8절).
    void SetColorVision(const ColorVisionSettings& settings) noexcept;
    const ColorVisionSettings& ColorVision() const noexcept;

    // UI 파이프라인을 만든 셰이더 집합이다(lease를 잡고 있다 — 닫혀 있으면 null). 렌더 lane에서만
    // 쓴다.
    render::ShaderSet* Shaders() const noexcept;
    Allocator& GetAllocator() const noexcept;

    // 렌더 lane에서 읽는다(시험은 lane이 멈춘 뒤 읽는다).
    const Stats& Statistics() const noexcept;
    // 머티리얼 진단 수다(Statistics와 같이 렌더 lane에서, 또는 lane이 쉴 때 — 캡처 기다림 뒤).
    UiMaterialDiagnostics MaterialDiagnostics() const noexcept;
    // pass 안 배경 복사(CopyPassTarget)가 실패해 건너뛴 흐림 그리기의 누계다(Docs/Design/UiToolkit
    // 18.4절 pass 안 캡처 규칙 4항 — 렌더러의 첫 실패만 Error 한 줄을 남기고 뒤는 이 수로만 센다
    // — 크기·형식이 계속 어긋나면 프레임마다 로그가 쌓이지 않게). 병렬 기록 함수가 세므로
    // 원자 값이고 어느 스레드에서나 읽는다. 0이 아니면 흐림 대상과 pass 대상의 크기·형식이 달랐다.
    uint64 BackdropCopyFailures() const noexcept;
    // 게임 lane이 넘겼지만 그리지 못한 UI 대상의 누계다(어느 스레드에서나 읽는다). Render는 스스로
    // 센다. AddPasses로 자기 그래프에 UI를 넣는 처리기는 넣지 못했거나 그래프 실행이 실패하면
    // NoteDroppedTargets로 알린다 — 게임 lane의 표면 기록기가 버려진 보관 표면을 다시 그린다.
    //
    // 사용 예(처리기 프레임 함수):
    //   if (!graph.Execute()) { uiRenderer.NoteDroppedTargets(packet.ui.Targets().Size()); }
    uint64 DroppedTargets() const noexcept;
    void NoteDroppedTargets(usize count) noexcept;

private:
    struct Pipelines;

    // format 대상을 그리는 묶음이다(감마 또는 선형 — Docs/Design/UiToolkit 53.8절 4항).
    Pipelines& PipelinesFor(graphics::PixelFormat format) noexcept;
    // output에 그리는 묶음이다. 없으면 null이다.
    Pipelines* FindPipelines(const UiPipelineTarget& output) noexcept;
    // format인 render target의 묶음을 찾거나 더한다. 새 묶음은 비어 있다.
    Result<Pipelines*> TargetPipelinesFor(graphics::PixelFormat format) noexcept;
    // batch를 그릴 파이프라인을 만든다. 다 만들지 못했으면 NotReady다.
    Result<void> PrepareTargetPipelines(graphics::Device& device, Pipelines& pipelines,
                                        const UiFrameBatch& batch, bool stencil) noexcept;
    // batch가 읽는 텍스처를 모두 지금 읽을 수 있는지 본다.
    Result<void> CheckTargetReads(const render::RenderTargetPassContext& context,
                                  const UiFrameBatch& batch,
                                  Span<const detail::UiMaterialBinding*> materials) noexcept;
    // 감마·선형 묶음을 만든다. 실패하면 만든 것을 모두 Retire한다.
    Result<void> BuildPipelineSets(graphics::Device& device, render::ShaderSet& shaders,
                                   UniquePtr<Pipelines>& gamma,
                                   UniquePtr<Pipelines>& linear) noexcept;
    // shaders로 UI 파이프라인·텍스처 slot을 pipelines에 만든다. 실패하면 만든 것을 Retire한다.
    Result<void> BuildPipelines(graphics::Device& device, render::ShaderSet& shaders,
                                graphics::PixelFormat format, Pipelines& pipelines) noexcept;

    struct WindowSurface {
        UiWindowSurfaceId id{};
        graphics::SwapChainHandle swapChain{};
        uint32 width = 0;
        uint32 height = 0;
        // 스왑체인의 지금 색 공간이다.
        graphics::SwapChainColorSpace colorSpace = graphics::SwapChainColorSpace::Srgb;
        // 마지막으로 물은 화면이다. displayKnown이 거짓이면 아직 답을 받지 못했다.
        graphics::SwapChainDisplay display{};
        uint64 displayQueriedMs = 0;
        bool displayKnown = false;
        bool displayStale = true;
        // 이 화면·설정에서 창이 HDR을 거절했다.
        bool hdrRefused = false;
        graphics::SwapChainPresentMode presentMode = graphics::SwapChainPresentMode::Direct;
        // Paced로 그릴 수 없었다. Direct를 청하거나 UI 셰이더를 다시 읽으면 지운다.
        bool pacedRefused = false;
        // 스왑체인을 다시 만드는 일(크기, 색 공간, 표시 방식)이 실패해 백버퍼가 없을 수 있다. 다음
        // ResizeWindowSurface가 크기가 같아도 다시 만든다.
        bool needsRebuild = false;
        // 표시 텍스처를 빌려 합성을 기록했고 아직 넘기지 않았다. pairHasGenerated는 생성 프레임도
        // 그렸는가다.
        bool pairAcquired = false;
        bool pairHasGenerated = false;
        // SetWindowInputTime이 준 값이다. FinishWindowFrame이 지운다.
        uint64 inputTime = 0;
    };

    // 게임 lane이 읽는 창 출력이다(resultGate_).
    struct PublishedOutput {
        UiWindowSurfaceId id{};
        UiWindowOutput output;
    };

    struct SurfaceResult {
        UiWindowSurfaceId id{};
        ErrorCode error = ErrorCode::None;
    };

    struct CaptureResult {
        uint64 id = 0;
        ErrorCode error = ErrorCode::None;
        Array<uint8> rgba;
    };

    // batch pass의 대상이다: 그래프 텍스처 또는 스왑 체인, 첫 pass의 load·clear(흐림 지점 뒤 구간
    // pass는 Load — Docs/Design/UiToolkit 18.9절 1).
    struct BatchTarget {
        render::GraphTexture texture{};
        graphics::SwapChainHandle swapChain{};
        render::GraphLoadAction load = render::GraphLoadAction::Clear;
        graphics::ClearColor clear{};
        // 회전 clip을 stencil로 그릴 수 있다(장면 대상은 stencil 경로가 없다 — 45.7절 SH-F4b 7항).
        bool stencil = true;
        // UI 층에 그릴 때 그 아래에 놓일 장면 층이다. 있으면 배경 흐림이 장면 위에 지금까지의 UI를
        // 얹은 그림을 읽는다(Docs/Design/Renderer 51.8.17절).
        render::GraphTexture scene{};
        // 이미 푼 머티리얼이다(ResolveMaterials). null이면 AddBatchPass가 푼다.
        const Span<const detail::UiMaterialBinding*>* materials = nullptr;
        // 마지막 pass가 그린 것을 알릴 곳이다. null이면 알리지 않는다.
        const render::RenderTargetPassReport* report = nullptr;
    };

    Result<void> AddBatchPass(render::RenderGraph& graph, render::RenderLaneContext& context,
                              const UiFrameBatch& batch, uint32 width, uint32 height,
                              UiMaterialTargetKind targetKind, const UiPipelineTarget& output,
                              const BatchTarget& target,
                              Span<const render::RenderHandle> producedTargets,
                              Span<const render::GraphTexture> producedTextures,
                              TraceScopeName& name) noexcept;
    // 표면 흐림 pass(45.6절 5항)를 넣는다: 같은 대상의 앞 pass가 그린 source를 사슬로 흐려
    // target(같은 크기)에 쓴다. source가 이 그래프에 없으면(앞 표면이 건너뜀) 건너뛴다.
    Result<void> AddSurfaceBlurPass(render::RenderGraph& graph, const UiFramePass& pass,
                                    render::GraphTexture target,
                                    Span<const render::RenderHandle> producedTargets,
                                    Span<const render::GraphTexture> producedTextures) noexcept;
    // pipelines의 stencil 변형(그리기 종류마다 Ignore·Equal, zone 쓰기 둘, 창 묶음이면 복사 둘)을
    // 처음 쓸 때 만든다(45.7절 SH-F4b). 실패하면 만든 것을 Retire하고 Error를 한 번 남긴 뒤 셰이더
    // 교체까지 다시 만들지 않는다(false).
    bool PrepareStencilPipelines(graphics::Device& device, Pipelines& pipelines) noexcept;
    // format 대상 묶음의 배경 복사 텍스처 칸에서 width x height 텍스처를 꺼낸다.
    Result<graphics::TextureHandle> PrepareBackdrop(graphics::Device& device, uint32 width,
                                                    uint32 height,
                                                    graphics::PixelFormat format) noexcept;
    WindowSurface* FindWindow(UiWindowSurfaceId id) noexcept;

    // --- 색각(UiLaneRendererColorVision.cpp — Docs/Design/Renderer 51.8.8절) ---

    // 창에 UI를 다 그린 뒤 색각 pass를 넣는다. 설정이 화면을 바꾸지 않으면 아무것도 하지 않는다.
    // 파이프라인·사본 텍스처를 준비하지 못하면 Error를 한 번 남기고 원래 색으로 둔다(성공).
    // 실패: 그래프에 pass를 넣지 못함.
    Result<void> AddColorVisionPass(render::RenderGraph& graph, graphics::Device& device,
                                    graphics::SwapChainHandle swapChain, uint32 width,
                                    uint32 height) noexcept;
    // 색각 파이프라인을 처음 쓸 때 만든다. 실패하면 셰이더 교체까지 다시 만들지 않는다(false).
    bool PrepareColorVisionPipeline(graphics::Device& device) noexcept;
    // 색각 파이프라인을 Retire하고 다시 만들 수 있게 둔다(셰이더 교체·Close).
    void RetireColorVision(graphics::Device& device) noexcept;

    // --- HDR 창(UiLaneRendererHdr.cpp) ---

    // 때가 되었으면 창의 화면을 다시 묻는다. 화면이 바뀌면 거절을 잊는다.
    void QueryWindowDisplay(WindowSurface& window, graphics::Device& device) noexcept;
    void PublishWindowOutput(const WindowSurface& window) noexcept;
    // target의 묶음을 창의 UI 층에 그린다. layers가 null이면 창 바탕색 위에 그리고 바로 합친다.
    Result<void> AddWindowLayerPass(render::RenderGraph& graph, render::RenderLaneContext& context,
                                    const UiFrameTarget& target, UiWindowLayers* layers,
                                    Span<const render::RenderHandle> producedTargets,
                                    Span<const render::GraphTexture> producedTextures) noexcept;
    // 배경 흐림이 읽을 그림을 만든다: 장면 층 위에 지금까지의 UI(그래프 밖 사본)를 얹는다.
    Result<render::GraphTexture> AddBackdropComposite(render::RenderGraph& graph,
                                                      graphics::Device& device,
                                                      render::GraphTexture scene,
                                                      graphics::TextureHandle layer, uint32 width,
                                                      uint32 height) noexcept;
    // 빌린 표시 텍스처를 돌려준다. 호스트가 FinishWindowFrame을 부르지 않고 버린 프레임도 여기서
    // 정리한다. 빌린 채로는 크기·색 공간·방식을 바꿀 수 없다.
    void ReleaseUnfinishedPair(WindowSurface& window, graphics::Device& device) noexcept;
    // 표시 텍스처를 빌려 생성 프레임(있으면)과 그린 프레임을 합성한다. inputs는 UI 층과 설정을
    // 채운 값이다.
    Result<void> AddPacedComposite(render::RenderGraph& graph, graphics::Device& device,
                                   WindowSurface& window, UiHdrCompositeInputs inputs,
                                   const UiWindowLayers& layers) noexcept;
    // 합성 파이프라인을 놓고 창들이 화면을 다시 묻게 한다(셰이더 교체·Close).
    void RetireHdrComposite(graphics::Device& device) noexcept;

    // --- 머티리얼(UiLaneRendererMaterials.cpp — 41.11절 b3b) ---

    // 문맥을 설치하거나(처음) 기다리는 행을 다시 판정하고, 놓인 머티리얼의 GPU 상태와 쓰지 않는
    // 묶음의 파이프라인을 Retire한다(AddPasses 맨 앞).
    void PrepareMaterialFrame(render::RenderLaneContext& context) noexcept;
    // batch 명령마다 머티리얼 묶기 값을 그래프 arena에 푼다(머티리얼 명령이 없으면 빈 Span).
    // depthFormat이 Unknown이 아니면 stencil pass다: zone 명령은 Equal, 나머지는 Ignore 변형
    // 파이프라인을 쓴다(45.7절 SH-F4b). 실패: arena 할당 실패.
    Result<Span<const detail::UiMaterialBinding*>>
    ResolveMaterials(render::RenderGraph& graph, graphics::Device& device,
                     const UiFrameBatch& batch, UiMaterialTargetKind targetKind,
                     const UiPipelineTarget& output, graphics::PixelFormat depthFormat) noexcept;
    Result<const detail::UiMaterialBinding*>
    ResolveMaterial(render::RenderGraph& graph, graphics::Device& device,
                    const DrawCommand& command, UiMaterialTargetKind targetKind,
                    const UiPipelineTarget& output, const UiPipelineStencil& stencil) noexcept;
    detail::UiMaterialGpuState* PrepareMaterialState(graphics::Device& device, UiMaterialId id,
                                                     const UiMaterialRow& row) noexcept;
    detail::UiMaterialPipeline*
    PrepareMaterialPipeline(graphics::Device& device, const UiMaterialRow& row, bool roundedBox,
                            UiMaterialTargetKind targetKind, const UiPipelineTarget& output,
                            bool noEncode, const UiPipelineStencil& stencil) noexcept;
    graphics::TextureHandle MaterialWhiteTexture(graphics::Device& device) noexcept;
    // resources가 쥔 Project 집합이 바뀌었으면 따라간다. 실패하면 앞 집합을 계속 쓰고 Error를
    // 집합마다 한 번 남긴다.
    void FollowProjectShaders(graphics::Device& device) noexcept;
    // material 하나를 새 RGBA16F 텍스처에 그리는 pass를 넣는다(ReadMaterialValues). 돌려준
    // 텍스처는 그래프 소유다. pass가 실행되면 그렸는지를 drawn에 적는다(그래프보다 오래 산다).
    Result<render::GraphTexture> AddMaterialValuesPass(render::RenderGraph& graph,
                                                       graphics::Device& device,
                                                       UiMaterialId material, uint32 width,
                                                       uint32 height, const UiMaterialTime& time,
                                                       bool& drawn) noexcept;
    // 모르는 id·tint 로그를 id마다 한 번 남긴다.
    void ReportMaterial(UiMaterialId id, const UiMaterialRow* own,
                        UiMaterialChoice choice) noexcept;
    // 장치 텍스처를 풀지 못한 Draw 행의 Error를 id마다 한 번 남긴다.
    void ReportUnresolvedTexture(UiMaterialId id, ErrorCode error) noexcept;
    // noise 시스템 텍스처가 없어 tint로 그린 Error를 빠진 동안 한 번 남긴다(41.17절 6항).
    void ReportNoiseUnavailable(UiMaterialId id, const char* reason) noexcept;
    detail::UiMaterialReport* FindMaterialReport(UiMaterialId id) noexcept;
    // 머티리얼 파이프라인을 모두 Retire한다(셰이더 교체·Close).
    void RetireMaterialPipelines(graphics::Device& device) noexcept;
    // 머티리얼 GPU 상태·흰 텍스처를 모두 Retire하고 문맥을 지운다(Close).
    void CloseMaterials(graphics::Device& device) noexcept;
    static bool MaterialBundleComplete(void* user, uint64 bundleId) noexcept;
    static render::RenderResourceState MaterialTextureState(void* user,
                                                            render::RenderHandle texture) noexcept;

    Allocator& allocator_;
    render::ShaderSet* shaders_ = nullptr;
    // 다시 만들기에 실패한 집합의 epoch다(0 = 없음 — 다음 교체까지 다시 시도하지 않는다). 교체는
    // 장면 프레임도 적용하므로 주소로 비교하지 않는다(놓은 집합의 주소가 새 집합에 다시 쓰일 수
    // 있다).
    uint64 failedShaderEpoch_ = 0;
    // 받지 못한 Project 집합의 epoch다(같은 집합을 프레임마다 다시 해 보지 않는다).
    uint64 failedProjectEpoch_ = 0;
    // Open(resources)로 열었으면 프레임마다 셰이더 교체를 받는 원천이다.
    render::EngineRenderResources* resources_ = nullptr;
    // 마지막 프레임 번호다. 프레임 밖에서 그리는 값 읽기가 텍스처 풀에 준다.
    uint64 lastFrame_ = 0;
    // UI 머티리얼 묶음의 Project 셰이더 집합이다(lease를 잡고 있다 — 없으면 null).
    render::ShaderSet* project_ = nullptr;
    // noise 시스템 텍스처를 꺼내는 내장 자원 팩이다(41.17절 — 없으면 null).
    const render::BuiltinResources* builtins_ = nullptr;
    // 머티리얼 텍스처 상태·장치 handle을 푸는 렌더 handle 표다(첫 AddPasses가 정한다).
    render::RenderHandleTable* handles_ = nullptr;
    UniquePtr<detail::UiMaterialGpuCache> materialGpu_;
    // 지금 AddPasses 대상의 머티리얼 시간이다(표면·장면 batch도 쓴다).
    UiMaterialTime materialTime_;
    // 창 대상의 형식이다(Open이 받은 값).
    graphics::PixelFormat format_ = graphics::PixelFormat::RGBA8Unorm;
    // 회전 clip stencil의 깊이·stencil 형식이다(Open이 고른다 — 없으면 Unknown, 45.7절 SH-F4b 8항).
    graphics::PixelFormat depthFormat_ = graphics::PixelFormat::Unknown;
    // 형식이 없어 회전 clip 명령을 건너뛴 Error, 장면 batch의 회전 clip Error를 남겼다(한 번씩).
    bool stencilUnavailableReported_ = false;
    bool sceneZonesReported_ = false;
    // 배경 칸이 모자라 pass를 못 그린 것을 이미 Error로 남겼다(처음 한 번만).
    bool backdropCapacityReported_ = false;
    // 대상 혼합 공간마다의 묶음이다(53.8절 4항 — 열려 있으면 둘 다 있다).
    UniquePtr<Pipelines> gammaPipelines_;
    UniquePtr<Pipelines> linearPipelines_;
    // 게임의 render target 형식마다의 묶음이다. 쓰는 파이프라인만 처음 그릴 때 만든다. 이미 더한
    // pass가 가리키므로 닫을 때까지 지우지 않는다.
    Array<UniquePtr<Pipelines>> targetPipelines_;
    ColorVisionSettings colorVision_;
    // 색각 파이프라인과 사본 텍스처 slot이다(처음 쓸 때 만든다 — 창 형식).
    graphics::PipelineHandle colorVisionPipeline_{};
    uint32 colorVisionSlot_ = graphics::MaxResourceSlots;
    bool colorVisionFailed_ = false;
    // 색각을 걸지 못한 프레임 수다(기록 함수가 주소로 받아 센다 — 처음만 Error 로그).
    platform::Atomic<uint64> colorVisionFailures_{0};
    UiHdrOutputSettings hdrOutput_;
    UiHdrComposite hdrComposite_;
    // 화면을 묻지 못한 것을 Warning으로 남겼다(처음 한 번만).
    bool displayQueryReported_ = false;
    UniquePtr<render::GraphResourcePool> pool_;
    Array<WindowSurface> windows_;
    platform::Mutex resultGate_;
    Array<SurfaceResult> results_;
    Array<PublishedOutput> outputs_;
    Array<CaptureResult> captures_;
    Stats stats_;
    // BackdropCopyFailures 누계다(기록 함수가 주소로 받아 센다).
    platform::Atomic<uint64> backdropCopyFailures_{0};
    platform::Atomic<uint64> droppedTargets_{0};
    UiMaterialTable materials_;
    // 머티리얼 판정 문맥이다(materialContextSet_ 거짓이면 표에 문맥을 주지 않았다 — 첫 AddPasses가
    // 정한다). 품질은 문맥이 없어도 여기 둔다.
    UiMaterialContext materialContext_;
    bool materialContextSet_ = false;
    // AddPasses마다 올리는 그래프 세대다(배경 텍스처 cache가 같은 그래프의 칸을 지킨다).
    uint64 graphGeneration_ = 0;
    // Render가 그래프에 넘기는 GPU 계측 장부다(SetGpuTrace — 없으면 null).
    render::GpuTrace* gpuTrace_ = nullptr;
};

} // namespace rocks::ui
