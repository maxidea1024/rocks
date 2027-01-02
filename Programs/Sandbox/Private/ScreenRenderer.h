#pragma once

#include "ScreenTerrainRows.h"
#include "ScreenTerrainShadowDraws.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Graphics/Device.h>
#include <Graphics/PacedFrameGate.h>
#include <GraphicsTypes/ChannelSwizzle.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/GpuTrace.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderLane.h>
#include <Meta/LaneTransfer.h>
#include <Platform/Atomics.h>
#include <Platform/File.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FrameGeneration.h>
#include <Renderer/PathTracingDenoiserRegistry.h>
#include <Renderer/RendererLaneScenes.h>
#include <Renderer/TemporalUpscalerRegistry.h>
#include <Task/WorkerScheduler.h>
#include <UiRender/UiFramePacket.h>
#include <UiRender/UiLaneRenderer.h>

// Sandbox 엔진 창 렌더 경로의 렌더 lane 쪽이다(Docs/Design/RenderBase 18.5절 1항 — SM1). 엔진 층이
// 아니라 실행 파일의 화면 마일스톤 장면 그리기다. 정식 장면 렌더러는 RS0 Renderer다.
//
// 프레임 그래프: SceneColor(RGBA16Float)·SceneDepth(D32Float, reversed-Z clear 0) → BasePass(내장
// 메시를 fallback 메시 셰이더로) → Tonemap(전체화면, 스왑체인 Clear) → UI(스왑체인 Load — packet의
// UI 프레임, 18.5절 9항) → (요청하면) ScreenCapture(스왑체인 내용을 capture 텍스처로 복사). 텍스처
// 표시 프레임은 장면 대신 TextureInspector 한 pass다(텍스처는 게임 lane이 올린 RenderHandle —
// 18.5절 7항). 그래프는 마지막 스왑체인 pass 뒤에 한 번 present한다.
//
// 창이 HDR로 나오거나 view 출력이 float이면 장면·UI가 스왑체인 대신 창의 층에 그리고 마지막 pass가
// 합친다(Renderer 51.8.17절). capture는 그때 SDR로 합친 그림이다.
//
// 창 스왑체인은 UI 창 표면이다(UiLaneRenderer가 가진다 — UE Slate가 창 viewport를 갖고 게임
// viewport가 그 백버퍼에 바로 그리는 구조). 게임 lane은 Ui()를 짝으로 한 LaneUiRenderer로 창 표면을
// 만들고 크기를 바꾼다. 프레임 함수는 packet의 창 id로 스왑체인을 찾고, 장면 pass 전에 packet
// 크기로 맞춘다.
//
// 사용 예(게임 lane):
//   screen::ScreenRenderer renderer(allocator, shaders::Host());
//   config.processor = &renderer;
//   lane.Start(config);
//   ui::LaneUiRenderer ui(allocator, lane, renderer.Ui());
//   auto window = ui.CreateWindowSurface(desc);
//   ... lane.SubmitFrame(Move(ticket), Move(packet), &screen::RenderScreen);
namespace sandbox::screen {

using namespace rocks;

// 그릴 항목 하나다(게임 lane이 카메라 상대 local → clip을 계산해 담는다 — 18.5절 2항).
struct ScreenItem {
    render::BuiltinMeshConstants constants;
    render::BuiltinMesh mesh = render::BuiltinMesh::Cube;
    // 렌더 handle 텍스처다(null이면 builtin). Pending·Failed면 typed 대체로 그린다(6.2절).
    render::RenderHandle texture;
    render::BuiltinTexture builtin = render::BuiltinTexture::White2D;
    // 앞면 컬로 그린다(물체·view 행렬식 부호가 다를 때 — UE bReverseCulling).
    bool reverseCull = false;
};

// 엔진 절차 텍스처다(Docs/Design/RenderBase 18.5절 6항 — SM6). 게임 lane(ScreenHost)이 메모리
// TexturePlatformData로 만들어 쿠킹 텍스처와 같은 업로드 경로로 올리고(18.5절 7항), 표시 목록의 앞
// 여섯 칸이 된다. None은 장면이다.
enum class InspectorView : uint8 {
    None,
    // 2D 4×4 RGBA8Unorm, mip 셋(0 빨강·초록 바둑판, 1 파랑, 2 흰색)
    Texture2D,
    // 2D 1×1 RGBA16Float (2, 1, 0.5) — HDR 표시(filmic)
    Hdr2D,
    // 2D 배열 1×1, 층 셋(빨강·초록·파랑)
    Texture2DArray,
    // cube 1×1, 면 여섯(+X 빨강, -X 청록, +Y 초록, -Y 자홍, +Z 파랑, -Z 노랑)
    Cube,
    // cube 배열 1×1, cube 둘(0은 Cube와 같은 색, 1은 흰색) — DeviceFeatures::textureCubeArray
    CubeArray,
    // 3D 1×1×4(z 0 빨강, 1 초록, 2 파랑, 3 흰색)
    Volume
};

inline constexpr uint32 InspectorViewCount = 7;
// lane과 렌더러를 만드는 프레임 slot 수다. 겹치는 프레임 수를 실행 중에 고를 수 있게 가장 많은
// 쪽으로 둔다(ScreenHost::SetFramesInFlight). 둘이 다르면 렌더러가 GPU가 아직 읽는 장면 행을 다시
// 쓴다.
inline constexpr uint32 ScreenFrameSlots = render::MaxFrameSlots;
// HDR 표시 텍스처의 값이다(장면 가운데 cube와 같은 색 — self-test가 같은 CPU 기준을 쓴다).
inline constexpr float InspectorHdrColor[3] = {2.0f, 1.0f, 0.5f};

// lane이 남길 수 있는 capture 자리 수다(self-test가 프레임마다 다른 표시를 읽는다 — 쿠킹
// 텍스처 시험이 텍스처마다 두 자리를 쓰므로 TestContent 텍스처가 늘면 함께 늘린다).
inline constexpr uint32 MaxCaptureSlots = 256;

// 표시하는 텍스처의 셰이더 성분 계열이다(PixelFormatInfo::shaderType — 정수 형식은 Load 엔트리).
enum class InspectorComponent : uint8 {
    Float,
    Uint,
    Int
};

// 표시 하나다(18.5절 7항). 게임 lane의 표시 목록 항목이 담고, 고른 것을 프레임 packet에 넣는다.
struct InspectorTexture {
    // 장치 텍스처의 렌더 handle이다(Pending·Failed면 typed 대체로 그린다 — 6.2절).
    render::RenderHandle handle;
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
    InspectorComponent component = InspectorComponent::Float;
    render::TextureInspectorDisplay display = render::TextureInspectorDisplay::Ldr;
    // 쿠킹 swizzle(셰이더가 적용 — view swizzle은 항등)이다.
    graphics::ChannelSwizzle swizzle;
    // 정수 형식의 값 → 표시 배율이다.
    float integerScale = 1.0f;
    // mip 0 크기다(depth는 volume만).
    uint32 width = 1;
    uint32 height = 1;
    uint32 depth = 1;
    // 배열 층 수(2D 배열)·cube 수(cube 배열), 그 밖은 1이다.
    uint32 layers = 1;
    uint32 mips = 1;
    // CPU Availability 텍스처다(올리지 않고 내장 검정 2D로 대체 — 6.5절).
    bool cpuPlaceholder = false;
};

// 고른 mip에서 고를 수 있는 층 수다(배열 층·cube 배열 원소·volume z texel, 그 밖 1).
uint32 InspectorLayerCount(const InspectorTexture& texture, uint32 mip) noexcept;

// 프레임 packet이다. items와 ui의 목록은 그 slot의 프레임 arena에 있다. ui 때문에 이동 전용이다.
struct ScreenPacket {
    // 그릴 창 표면과 게임 lane이 본 창 크기다(렌더 lane이 장면 pass 전에 스왑체인을 이 크기로
    // 맞춘다).
    ui::UiWindowSurfaceId window;
    uint32 width = 0;
    uint32 height = 0;
    // 장면 위에 그릴 UI 프레임이다(LaneUiRenderer::RecordWindows — 대상이 없으면 UI 없음). 대상의
    // 창은 window여야 한다.
    ui::UiFramePacket ui;
    // 장면이 읽는 UI 표면이다(월드 위젯의 보관 타깃 — Docs/Design/UiToolkit 53.11.7절 UH6e4). 창
    // 대상이 없는 표면만이고, 장면 그래프보다 먼저 자기 그래프로 그린다.
    ui::UiFramePacket surfaces;
    Span<const ScreenItem> items;
    // 게임 lane 렌더 장면 연결의 packet이다(Docs/Design/Renderer 23.7절 RS0b4d — 월드 순, 사라진
    // 장면은 먼저 적용한다). 비어 있지 않고 장면 색이 나오면 내장 items 대신 Renderer 장면을 tone
    // map한다.
    Span<const render::RendererFramePacket> scenes;
    Span<const render::RenderSceneId> removedScenes;
    // subsurface profile atlas 표본 채널이다(Renderer 32.6.10절 — 게임 lane이 설정을 읽어 싣는다).
    render::SubsurfaceSamplingChannel subsurfaceSamplingChannel =
        render::SubsurfaceSamplingChannel::MaxMeanFreePath;
    // 장치 기본 이방성이다(Renderer 33.2절 — 게임 lane이 render.max_anisotropy를 읽어 싣는다).
    uint32 maxAnisotropy = graphics::DefaultDeviceMaxAnisotropy;
    // sparse volume texture GPU 자원을 만드는가다(Renderer 48.8절 4 —
    // render.sparse_volume_texture).
    bool sparseVolumeTextures = true;
    // 스트리밍 설정이다(Renderer 48.9절 9 — render.sparse_volume_texture.streaming.*).
    render::SparseVolumeTextureStreamingSettings sparseVolumeTextureStreaming;
    // 지형 렌더 설정이다(Renderer 45.2.9절 TNR1b3 — 게임 lane이 TerrainRenderSettingsFromCVars()로
    // 싣는다).
    render::TerrainRenderSettings terrain;
    // 후처리 사슬 설정이다(Renderer 41.6c절 개정 606 — 게임 lane이 PostChainSettingsFromCVars()로
    // 싣는다).
    render::PostChainSettings postChain;
    // 볼륨 구름 설정이다(Renderer 44.5f절 VC6h2 — 게임 lane이 VolumetricCloudSettingsFromCVars()로
    // 싣는다).
    render::VolumetricCloudSettings volumetricCloud;
    // 그 밖의 실행 중 렌더러 설정이다(Renderer 53.1절 FU1 — 게임 lane이
    // RendererSystemSettingsFromCVars()로 만든다).
    render::RendererSystemSettings system;
    // 프레임 생성 설정이다(Renderer 57.7절 — 게임 lane이 FillFrameGenerationSettings로 채운다).
    render::FrameGenerationSettings frameGeneration;
    // 이 프레임이 입력을 읽은 시각(ns, platform::MonotonicNanoseconds)이다. 0이면 재지 않는다.
    uint64 inputTime = 0;
    // 표시를 기다리는 자리의 표다. 프레임 생성을 쓰는 창에서만 있다. 그리지 못한 프레임은 packet이
    // 사라지면서 돌려준다.
    graphics::PacedFrameTicket ticket;
    graphics::ClearColor clear;
    render::TonemapConstants tonemap;
    // null이 아니면 마지막 pass 뒤 스왑체인 내용(UI 포함)을 이 텍스처(RGBA8Unorm RenderTarget,
    // 스왑체인과 같은 크기)에 복사하고 lane이 captureSlot 자리에 읽어 둔다(self-test).
    render::RenderHandle capture;
    // null이 아니면 생성 프레임도 이 텍스처(capture와 같은 형식과 크기)에 담는다. 생성하지 않은
    // 프레임은 담지 않는다. capture가 있어야 한다.
    render::RenderHandle generatedCapture;
    uint32 captureSlot = 0;
    // 이 프레임의 번호다(ScreenHost::FramesSubmitted — 1부터).
    uint64 number = 0;
    // 참이면 장면 대신 텍스처 표시를 그린다(SM6·SM7). 층·mip은 게임 lane이 범위 안으로 맞춘다.
    bool inspecting = false;
    InspectorTexture inspector;
    uint32 inspectorLayer = 0;
    uint32 inspectorMip = 0;
};

// 표면 반납 대기 작업 값이다(창 표면 파괴 뒤 — Android 표면 소실 handshake).
struct SurfaceReleaseWait {
    uint32 reserved = 0;
};

// Renderer 장면 도우미를 닫는 작업 값이다(종료 — 프레임이 멈춘 뒤, lane 자원 닫기 전).
struct ScenesClose {
    uint32 reserved = 0;
};

// capture 텍스처 생성 작업 값이다.
struct CaptureCreate {
    render::RenderHandle handle;
    uint32 width = 0;
    uint32 height = 0;
};

} // namespace sandbox::screen

ROCKS_LANE_TRANSFERABLE(sandbox::screen::ScreenPacket);
ROCKS_LANE_TRANSFERABLE(sandbox::screen::SurfaceReleaseWait);
ROCKS_LANE_TRANSFERABLE(sandbox::screen::CaptureCreate);
ROCKS_LANE_TRANSFERABLE(sandbox::screen::ScenesClose);

namespace sandbox::screen {

// 장면 pass가 쓰는 대상이다. SDR 창은 스왑체인이고, 아니면 창의 장면 층이다(Renderer 51.8.17절).
struct ScreenTarget {
    graphics::SwapChainHandle swapChain{};
    render::GraphTexture layer{};
    graphics::PixelFormat layerFormat = graphics::PixelFormat::RGBA8UnormSrgb;

    bool IsLayer() const noexcept {
        return !layer.IsNull();
    }

    // 그래프의 첫 pass가 지우고 쓰는 대상으로 선언한다.
    void Declare(render::GraphPassAccesses& accesses,
                 const graphics::ClearColor& clear) const noexcept;
};

// 이 프레임의 그림을 읽을 갈무리 텍스처다. 담지 않은 것은 null이다.
struct ScreenCaptures {
    graphics::TextureHandle rendered;
    graphics::TextureHandle generated;
};

// 텍스처 표시 파이프라인 종류 수다(float 다섯 차원 + 정수 2D·2D 배열·volume × uint·int).
inline constexpr uint32 InspectorKindCount = 11;

// lane 쪽 통계다. lane이 끝난 뒤(Join) 게임 lane이 읽는다.
struct ScreenRendererStats {
    uint64 framesRendered = 0;
    // 스왑체인이 없어(표면 없음·소실) 건너뛴 프레임 수다.
    uint64 framesSkipped = 0;
    uint64 graphFailures = 0;
    uint64 captures = 0;
    // 그래프가 낸 present 수(GraphStats::presents 합)와 장치 PresentCount 증가 합이다(프레임마다
    // 1이면 framesRendered와 같다).
    uint64 presents = 0;
    uint64 devicePresents = 0;
    // UI pass를 붙인 프레임 수와 UI를 빼고 그린 횟수(창 불일치·AddPasses 실패)다.
    uint64 uiFrames = 0;
    uint64 uiFailures = 0;
    // 텍스처 표시로 그린 프레임 수다.
    uint64 inspectorFrames = 0;
    // Renderer 장면(게임 월드 — RS0b4d)을 tone map한 프레임 수다.
    uint64 rendererSceneFrames = 0;
    // 텍스처 표시가 준비되지 않은 handle을 대체(typed 대체·검정)로 그린 프레임 수다.
    uint64 inspectorFallbacks = 0;
    // 프레임 생성을 쓰는 창으로 내보낸 그린 프레임 수다.
    uint64 pacedFrames = 0;
};

// 외부 업스케일러를 이 실행에서 쓸 수 있는가다.
enum class ScreenUpscalerSupport : uint8 {
    // 이 빌드나 폴더에 없다(SDK·DLL 없음).
    Missing,
    // 이 그래픽 카드나 드라이버가 지원하지 않는다.
    Unsupported,
    Supported
};

// 옵션창이 고를 수 있는지 묻는 렌더러 기능이다. 값은 비트 번호다.
enum class ScreenFeature : uint8 {
    // 장치가 Radia를 돌릴 수 있다.
    Radia,
    // 쿠킹이 메시 거리장을 담았다(Radia가 쓴다).
    MeshDistanceFields,
    // 장치가 Polyte를 그릴 수 있다.
    Polyte,
    // 장치와 엔진 셰이더가 광선 추적 장면을 만들 수 있다.
    RayTracing,
    // 쿠킹이 광선이 맞은 자리의 머티리얼 셰이더를 담았다(광선 추적과 경로 추적이 쓴다).
    RayHitMaterials,
    // 엔진 셰이더에 경로 추적이 있다.
    PathTracing,
    // 장치와 엔진 셰이더가 프레임을 생성할 수 있다.
    FrameGeneration
};

// 렌더 lane 처리기다. 엔진 렌더 자원·파이프라인 캐시·그래프 풀·UI 렌더러를 lane에서 만들고 lane에서
// 정리한다. allocator와 host는 이 객체보다 오래 산다. upscalers는 플러그인 업스케일러 공장
// 등록부(호스트 서비스 — Renderer 50.7절 UP3c, null이면 엔진 FSR만)이고 이 객체보다 오래 산다.
// startup은 렌더러를 만들 때 한 번 정하는 설정이다(Renderer 53.1절 FU1).
class ScreenRenderer final : public render::RenderLaneProcessor {
public:
    ScreenRenderer(Allocator& allocator, const render::EngineShaderHost& host,
                   const render::RendererStartupSettings& startup,
                   const render::TemporalUpscalerRegistry* upscalers = nullptr,
                   const render::PathTracingDenoiserRegistry* denoisers = nullptr) noexcept;
    ~ScreenRenderer() noexcept;
    ScreenRenderer(const ScreenRenderer&) = delete;
    ScreenRenderer& operator=(const ScreenRenderer&) = delete;

    // lane 쪽 UI 렌더러다(창 표면 테이블 — 게임 lane LaneUiRenderer의 짝). lane 객체 주소라 게임
    // lane이 LaneUiRenderer에 넘겨도 된다. 장치는 렌더 lane에서만 만진다.
    ui::UiLaneRenderer& Ui() noexcept {
        return ui_;
    }

    // 창 그래프의 GPU 계측 장부다(RenderBase 13절). 게임 lane이 거둔 통지를 Consume에 넘긴다.
    render::GpuTrace& GpuTimes() noexcept {
        return gpuTimes_;
    }

    Result<void> OnLaneStart(render::RenderLaneContext& context) noexcept override;
    void OnLaneStop(render::RenderLaneContext& context) noexcept override;

    render::EngineRenderResources* EngineResources() noexcept override {
        return &resources_;
    }

    // lane이 끝난 뒤 게임 lane이 읽는다.
    const ScreenRendererStats& Stats() const noexcept {
        return stats_;
    }

    // 업스케일러 method(render::TemporalUpscalerMethod의 값 1–5)를 쓸 수 있는가다. lane 시작이
    // 정한다: 그 전에는 Missing이다. 아무 스레드에서나 부른다.
    ScreenUpscalerSupport UpscalerSupport(uint32 method) const noexcept;
    // 그 업스케일러의 버전이다. 모르거나 없으면 모두 0이다. 정하는 때와 스레드 규칙은
    // UpscalerSupport와 같다.
    render::UpscalerVersion UpscalerVersionOf(uint32 method) const noexcept;
    // 기능 feature를 이 실행에서 쓸 수 있는가다. 정하는 때와 스레드 규칙은 UpscalerSupport와 같다.
    bool Supports(ScreenFeature feature) const noexcept;

    // 창이 마지막 프레임을 프레임 생성으로 내보냈는가다. 게임 lane이 표시를 기다릴지 정한다.
    // 아무 스레드에서나 부른다.
    bool IsPaced() const noexcept {
        return paced_.Load<platform::MemoryOrder::Relaxed>();
    }

    // 지금까지 화면에 넘긴 생성 프레임 수다. 표시 프레임률을 낼 때 쓴다. 아무 스레드에서나 부른다.
    uint64 GeneratedFrames() const noexcept {
        return generatedFrames_.Load<platform::MemoryOrder::Relaxed>();
    }

    // 머티리얼을 기다리는 지형이나 지형 편집 표시가 없이 장면을 그린 마지막 프레임의 번호다(없으면
    // 0). lane이 도는 동안에도 게임 lane에서 읽을 수 있다.
    uint64 LastCompleteTerrainFrame() const noexcept {
        return lastCompleteTerrainFrame_.Load<platform::MemoryOrder::Relaxed>();
    }

    // LastCompleteTerrainFrame과 같되 화면에 지형이 하나라도 보인 프레임만 센다. 지형이 아직
    // 장면에 오지 않은 프레임을 다 그린 것으로 치지 않는다.
    uint64 LastDrawnTerrainFrame() const noexcept {
        return lastDrawnTerrainFrame_.Load<platform::MemoryOrder::Relaxed>();
    }

    // capture 자리의 마지막 픽셀(RGBA8, 첫 행이 위)이다(비었으면 그 자리에 capture가 없었다).
    const Array<uint8>& CapturedPixels(uint32 slot = 0) const noexcept {
        return captured_[slot < captured_.Size() ? slot : 0];
    }

    // 마지막으로 담은 생성 프레임의 픽셀(CapturedPixels와 같은 형식과 크기)이다. 생성 프레임을 담은
    // 적이 없으면 비어 있다. lane이 끝난 뒤 읽는다.
    const Array<uint8>& GeneratedPixels() const noexcept {
        return generatedPixels_;
    }

    // 그 자리의 마지막 capture 프레임이 지형을 그림자에 그린 수다(capture가 없었으면 모두 0).
    const ScreenTerrainShadowDraws& CapturedTerrainShadowDraws(uint32 slot) const noexcept {
        return capturedTerrainShadows_[slot < MaxCaptureSlots ? slot : 0];
    }

    // 그 자리의 마지막 capture 프레임에 첫 장면의 볼륨 라이트맵이 쓰던 수다(capture가 없었으면 모두
    // 0).
    const render::VolumeLightmapStats& CapturedVolumeLightmap(uint32 slot) const noexcept {
        return capturedVolumeLightmaps_[slot < MaxCaptureSlots ? slot : 0];
    }

    // 그 자리의 마지막 capture 프레임이 지형을 그린 길이다(capture가 없었으면 모두 0).
    const ScreenTerrainRows& CapturedTerrainRows(uint32 slot) const noexcept {
        return capturedTerrainRows_[slot < MaxCaptureSlots ? slot : 0];
    }

    uint32 CaptureWidth() const noexcept {
        return captureWidth_;
    }

    uint32 CaptureHeight() const noexcept {
        return captureHeight_;
    }

    // capture하는 프레임마다 픽셀을 path에 이어 쓴다(`--capture-video`). 첫 capture를 요청하기 전에
    // 게임 lane이 부른다. 경로를 열지 못하면 InvalidArgument다.
    Result<void> OpenVideo(const char* path) noexcept;

    // 이어 쓴 프레임 수다. 하나라도 쓰지 못했으면 0이다(lane이 끝난 뒤 읽는다).
    uint64 VideoFrames() const noexcept {
        return videoFailed_ ? 0 : videoFrames_;
    }

    // lane 시작이 엔진 렌더 자원을 열었는가(lane이 끝난 뒤 읽는다).
    bool OpenedResources() const noexcept {
        return opened_;
    }

    // 연 엔진 셰이더 집합이 쿠킹 라이브러리였는가와 그 셰이더 형식 id다(ShaderSystem 16.1절
    // SSD48 — lane이 끝난 뒤 읽는다).
    bool OpenedCookedShaders() const noexcept {
        return resources_.OpenedFromCookedLibrary();
    }

    StringView ShaderFormat() const noexcept {
        return resources_.FormatId();
    }

private:
    friend void RenderScreen(render::RenderFrameContext& context, ScreenPacket& packet) noexcept;
    friend void CreateCapture(render::RenderLaneContext& context, CaptureCreate& value) noexcept;
    friend void CloseScenesOnLane(render::RenderLaneContext& context, ScenesClose& value) noexcept;

    // 메시 파이프라인(뒤면 컬 0, 앞면 컬 1)·tone map·텍스처 표시 파이프라인 요청을 준비한다.
    Result<void> PrepareRequests() noexcept;
    // 셰이더 교체 뒤 요청과 UI 파이프라인을 새 집합으로 다시 만든다. 요청 준비가 실패하면 false다
    // (UI 다시 만들기 실패는 Error를 남기고 옛 UI 파이프라인으로 계속 그린다).
    // 바뀐 것이 없어도 프레임마다 부른다: 파이프라인 미리 만들기의 설정(prewarm)을 적용하고 청한다.
    bool ApplyShaderSwap(render::RenderFrameContext& context,
                         const render::PipelinePrewarmSettings& prewarm) noexcept;
    // packet의 장면이나 텍스처 표시를 더한다. 창이 층을 요구하거나(HDR, 프레임 생성) view 출력이
    // float이면 장면 층을 만들어 그리고 target에 돌려준다. 실패하면 false다.
    bool AddScene(render::RenderFrameContext& context, render::RenderGraph& graph, bool needsLayer,
                  const ScreenPacket& packet, ScreenTarget& target) noexcept;
    // Renderer 장면(packet.scenes)을 그린다 — 렌더러 후처리 사슬이 장면 색 view를 target에 쓴다
    // (Renderer 29.2절). format은 target의 형식이다. 장면 색이 없으면(view 없음) false이고 target에
    // 아무 pass도 더하지 않는다(호출자가 내장 장면으로 그린다).
    bool AddRendererScenes(render::RenderFrameContext& context, render::RenderGraph& graph,
                           const ScreenTarget& target, graphics::PixelFormat format,
                           const ScreenPacket& packet) noexcept;
    // 장면 색을 target에 tone map한다(target의 첫 pass — Clear). 실패하면 false다.
    bool AddTonemapPass(render::RenderGraph& graph, render::GraphTexture sceneColor,
                        const ScreenTarget& target, const ScreenPacket& packet) noexcept;
    // 그래프 실행 뒤 장면 도우미가 넘긴 handle을 lane Retire한다.
    void RetireSceneHandles(render::RenderLaneContext& context) noexcept;
    // 그래프 없이 끝나는 프레임의 장면 프레임을 닫는다(SVT 소스 놓기·picking 거부 결과 —
    // RendererLaneScenes::FinishFrame) 뒤 장면 handle을 회수한다.
    void DropSceneFrame(render::RenderLaneContext& context, const ScreenPacket& packet) noexcept;
    // 장면 pass(BasePass·Tonemap)를 더한다. 실패하면 false다(통계를 올렸다).
    bool AddScenePasses(render::RenderFrameContext& context, render::RenderGraph& graph,
                        const ScreenTarget& target, const ScreenPacket& packet) noexcept;
    // 텍스처 표시 pass를 더한다(장면 대신 — 18.5절 6항). 실패하면 false다(통계를 올렸다).
    bool AddInspectorPass(render::RenderFrameContext& context, render::RenderGraph& graph,
                          const ScreenTarget& target, const ScreenPacket& packet) noexcept;
    // packet의 UI 대상을 같은 스왑체인에 Load로 더한다(18.5절 9항). layers가 있으면 창의 UI 층에
    // 쌓는다. 더하지 못한 대상 수를 돌려준다.
    usize AddUiPasses(render::RenderFrameContext& context, render::RenderGraph& graph,
                      ScreenPacket& packet, ui::UiWindowLayers* layers) noexcept;
    // 창을 어떻게 내보낼지 정하고 색 공간을 고른다(Renderer 51.8.17절과 57.7절). 창에 첫 pass를
    // 선언하기 전에 부른다. 실패하면 false다(통계와 로그를 남겼다).
    bool SelectWindowOutput(render::RenderFrameContext& context, const ScreenPacket& packet,
                            graphics::SwapChainColorSpace& colorSpace) noexcept;
    // 생성 프레임의 장면 층을 만들어 layers에 넣는다. 만들지 않는 프레임이면 비워 둔다. 실패하면
    // false다(통계를 올렸다).
    bool AddGeneratedScene(render::RenderGraph& graph, const ScreenTarget& target,
                           graphics::SwapChainColorSpace colorSpace, const ScreenPacket& packet,
                           ui::UiWindowLayers& layers) noexcept;
    // 장면 층과 UI 층을 합쳐 창에 쓴다. 갈무리를 요청한 프레임이면 captures에 그 장치 텍스처를
    // 돌려준다. 실패하면 false다(통계를 올렸다).
    bool AddLayerComposite(render::RenderFrameContext& context, render::RenderGraph& graph,
                           ui::UiWindowLayers& layers, const ScreenPacket& packet,
                           ScreenCaptures& captures) noexcept;
    // 창에 그린 프레임을 끝낸다. 성공한 프레임은 표시로 넘기고 아니면 버린다. 표는 어느 쪽이든
    // 돌아간다. 넘기지 못하면 false다(lane 실패로 남긴다).
    bool FinishWindow(render::RenderFrameContext& context, ScreenPacket& packet,
                      graphics::SwapChainHandle swapChain, bool executed) noexcept;
    // 프레임 생성의 이력과 셰이더를 놓는다.
    void CloseFrameGeneration(render::RenderLaneContext& context) noexcept;
    // 갈무리 텍스처 handle의 장치 텍스처다. 요청이 없거나 크기가 창과 다르거나 준비되지 않았으면
    // null이다.
    graphics::TextureHandle CaptureTexture(render::RenderFrameContext& context,
                                           render::RenderHandle handle) const noexcept;
    // capture를 요청했으면 스왑체인 마지막 내용을 capture 텍스처로 복사하는 pass를 더하고 그
    // 텍스처를 돌려준다(아니면 null).
    graphics::TextureHandle AddCapturePass(render::RenderFrameContext& context,
                                           render::RenderGraph& graph,
                                           graphics::SwapChainHandle swapChain,
                                           const ScreenPacket& packet) noexcept;
    // 그래프를 실행하고 captures를 읽는다(그린 프레임은 slot 자리). 그래프가 실패하면 false다.
    bool FinishFrame(render::RenderFrameContext& context, render::RenderGraph& graph,
                     const ScreenCaptures& captures, uint32 slot,
                     Span<const render::RendererFramePacket> scenes) noexcept;

    // 읽은 capture를 영상 파일에 이어 쓴다. 실패하면 Error 로그 한 번 뒤 더 쓰지 않는다.
    void WriteVideoFrame(const Array<uint8>& pixels) noexcept;
    // 화면 크기의 갈무리 텍스처를 pixels에 읽는다. 실패는 Error로 남기고 false다.
    bool ReadCapture(graphics::Device& device, graphics::TextureHandle texture,
                     Array<uint8>& pixels) noexcept;

    Allocator& allocator_;
    const render::EngineShaderHost& host_;
    // 이번 프레임 크기(스왑체인 크기)다.
    uint32 width_ = 0;
    uint32 height_ = 0;
    // capture 텍스처 크기다(CreateCapture — 프레임 크기와 다르면 복사하지 않는다).
    uint32 captureTargetWidth_ = 0;
    uint32 captureTargetHeight_ = 0;
    render::EngineRenderResources resources_;
    ui::UiLaneRenderer ui_;
    UniquePtr<render::PipelineCache> cache_;
    UniquePtr<render::GraphResourcePool> pool_;
    render::GpuTrace gpuTimes_;
    render::GraphicsPipelineRequest meshRequests_[2];
    render::GraphicsPipelineRequest tonemapRequest_;
    // 차원·성분 계열마다의 텍스처 표시 요청이다(ScreenRenderer.cpp InspectorKinds 순서).
    render::GraphicsPipelineRequest inspectorRequests_[InspectorKindCount];
    // 요청마다 PS 텍스처 slot이다(값 1 위치 — Docs/Design/RenderBase 9.13절).
    uint32 meshTextureSlot_ = graphics::MaxResourceSlots;
    uint32 tonemapTextureSlot_ = graphics::MaxResourceSlots;
    uint32 inspectorTextureSlots_[InspectorKindCount] = {};
    Array<Array<uint8>> captured_;
    Array<uint8> generatedPixels_;
    // capture 자리마다의 지형 그림자 그리기 수와, 지금까지 캐시에 그린 수의 합이다.
    ScreenTerrainShadowDraws capturedTerrainShadows_[MaxCaptureSlots];
    // capture 자리마다의 지형을 그린 길과, 지금 그리는 프레임의 것이다(렌더 lane).
    ScreenTerrainRows capturedTerrainRows_[MaxCaptureSlots];
    ScreenTerrainRows frameTerrainRows_;
    uint64 terrainShadowCacheDraws_ = 0;
    // capture 자리마다의 볼륨 라이트맵 수다.
    render::VolumeLightmapStats capturedVolumeLightmaps_[MaxCaptureSlots];
    uint32 captureWidth_ = 0;
    uint32 captureHeight_ = 0;
    platform::File video_;
    uint32 videoWidth_ = 0;
    uint32 videoHeight_ = 0;
    uint64 videoFrames_ = 0;
    bool videoFailed_ = false;
    ScreenRendererStats stats_;
    // Renderer 장면 도우미(RS0b4d)다. 열지 못하면 장면 packet을 무시하고 내장 장면을 그린다.
    // 업스케일러마다 두 비트(등록됨, 지원함)다. lane 시작이 쓰고 게임 lane이 읽는다.
    platform::Atomic<uint32> upscalerSupport_{0};
    // upscalerSupport_보다 먼저 쓰고 나중에 읽는다.
    render::UpscalerVersion upscalerVersions_[render::TemporalUpscalerMethodCount];
    // ScreenFeature마다 한 비트다. 위와 같은 규칙이다.
    platform::Atomic<uint32> features_{0};
    WorkerScheduler scheduler_;
    render::RendererLaneScenes scenes_;
    Array<render::RenderHandle> sceneRetired_;
    Array<render::RendererSceneOutput> sceneOutputs_;
    // 창의 프레임 생성이다(Renderer 57.7절). 이번 프레임에 창이 쓰는 표시 방식도 함께 둔다.
    render::FrameGeneration generation_;
    graphics::SwapChainPresentMode presentMode_ = graphics::SwapChainPresentMode::Direct;
    platform::Atomic<bool> paced_{false};
    platform::Atomic<uint64> generatedFrames_{0};
    platform::Atomic<uint64> lastCompleteTerrainFrame_{0};
    platform::Atomic<uint64> lastDrawnTerrainFrame_{0};
    bool scenesWarned_ = false;
    bool opened_ = false;
    // UI를 뺀 프레임의 Warning을 이미 남겼다.
    bool uiWarned_ = false;
    bool compositeWarned_ = false;
};

// 프레임 packet 작업이다.
void RenderScreen(render::RenderFrameContext& context, ScreenPacket& packet) noexcept;

// 표면 작업이다(5.2절 — Android 표면 소실 handshake). 창 표면을 파괴한(스왑체인 Retire) 뒤
// 장치가 끝날 때까지 기다린다. 창 표면 생성·resize·파괴는 UI 창 표면 작업이다(18.5절 9항).
void WaitSurfaceRelease(render::RenderLaneContext& context, SurfaceReleaseWait& value) noexcept;

// Renderer 장면 도우미를 닫고 그 handle을 lane Retire한다(자원 작업 — 종료 3단계 WaitFramesIdle 뒤:
// OnLaneStop에서 닫으면 그 Retire가 장치 WaitIdle 뒤에 처리되어 closure 검사가 Busy다).
void CloseScenesOnLane(render::RenderLaneContext& context, ScenesClose& value) noexcept;

// capture 텍스처를 만들어 handle에 잇는다(자원 작업).
void CreateCapture(render::RenderLaneContext& context, CaptureCreate& value) noexcept;

} // namespace sandbox::screen
