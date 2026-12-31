#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FrameInterpolation.h>

// 창 하나의 프레임 생성이다(Docs/Design/Renderer 57.7절 FG4). 이번 프레임에 생성할지를 정하고,
// 생성하면 보간 pass를 넣어 생성 프레임의 장면 층을 준다. 두 장을 합성하고 내보내는 것은 창을 가진
// ui::UiLaneRenderer가 한다. 편집 viewport는 쓰지 않는다.
//
// 사용 예(렌더 lane, 창마다 객체 하나):
//   FrameGeneration generation(allocator);
//   // 프레임마다:
//   const auto wanted = generation.SelectPresentMode(device.Caps(), shaders,
//   packet.frameGeneration); auto mode = ui.SetWindowPresentMode(window, device, wanted);
//   ... 장면을 layers.scene에 그리고 UI 층을 쌓는다 ...
//   FrameGenerationInputs inputs;
//   inputs.settings = packet.frameGeneration;
//   inputs.presentMode = mode.Value();
//   inputs.sceneLayer = layers.scene;
//   ... 형식·창 크기·장면 출력·view 결과·색 공간·셰이더를 채운다 ...
//   auto generated = generation.AddPasses(graph, cache, inputs);
//   if (!generated) { ... 이 그래프를 버린다 ... }
//   layers.generated = generated.Value().color;
//   ... AddWindowComposite, Execute, FinishWindowFrame ...
//   generation.FinishFrame(executed);
//   generation.TakeRetiredHandles(retired);   // 렌더 lane에 Retire한다
//   // 창을 닫거나 장치를 놓기 전에:
//   generation.Close();
//   generation.TakeRetiredHandles(retired);
//
// 스레드: 모두 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

struct RendererSceneOutput;
struct RenderViewResult;

// 프레임 생성 방식이다(render.frame_generation 값).
enum class FrameGenerationMethod : uint8 {
    None = 0,
    Fsr = 1
};

// 창의 프레임 생성 설정이다. 게임 lane이 FillFrameGenerationSettings(Renderer/RendererSettings.h)로
// 채워 프레임 packet에 싣는다.
struct FrameGenerationSettings {
    FrameGenerationMethod method = FrameGenerationMethod::None;
    // 생성 프레임 자리에 그리는 그림이다(진단).
    FrameInterpolationView view = FrameInterpolationView::Scene;

    bool operator==(const FrameGenerationSettings&) const noexcept = default;
};

// 생성하지 않은 이유다(57.7절의 표).
enum class FrameGenerationSkipReason : uint8 {
    // 생성했다.
    None,
    // 설정이 끔이거나 창이 Direct다. 통계에 세지 않는다.
    Disabled,
    // 창에 그린 장면 view가 없다(메뉴, 로딩, 텍스처 검사).
    NoScene,
    // 창에 그린 장면 view가 둘 이상이다(분할 화면).
    MultipleViews,
    // 직교 투영이거나, 장면 깊이가 없거나, 장면 사각형이 창을 벗어나거나, 그 view의 결과가 없다.
    UnsupportedView,
    // 창이나 렌더 크기가 보간의 최소 크기보다 작다.
    TooSmall,
    // 카메라 cut이나 view의 첫 프레임이다. 이 프레임부터 이력을 새로 쌓는다.
    HistoryReset,
    // 앞 장면 층이 없거나 크기·사각형·형식·전달 함수·HDR 밝기 범위·왜곡 여부가 바뀌었다.
    NoHistory,
    Count
};

// 이유의 이름이다(로그·OSD, 정적 문자열).
ROCKS_RENDERER_API const char*
FrameGenerationSkipReasonName(FrameGenerationSkipReason reason) noexcept;

// 판정에 쓰는 이번 프레임의 사실이다.
struct FrameGenerationFacts {
    bool enabled = false;
    // 창에 그린 장면 view 수다.
    uint32 displayedViews = 0;
    // 원근 투영이고 깊이와 창 안의 장면 사각형이 있는가다.
    bool supportedView = false;
    IntVec2 windowSize;
    IntVec2 renderSize;
    bool historyReset = false;
};

// 이력을 보기 전에 알 수 있는 이유다. 표의 위에서부터 보아 먼저 맞는 것을 준다. NoHistory는
// 이력을 가진 FrameInterpolation이 정하므로 여기서는 나오지 않는다. None이면 이력만 있으면
// 생성한다.
ROCKS_RENDERER_API FrameGenerationSkipReason
EvaluateFrameGeneration(const FrameGenerationFacts& facts) noexcept;

// HDR 창의 optical flow가 쓰는 (최소, 최대) 휘도다(57.3절 D6). 장면 층은 1.0이 paper white라, 이
// 최대값을 주면 화면이 낼 수 있는 가장 밝은 값이 1이 된다. 화면 최대 휘도(nit)가 0 이하이거나
// 유한하지 않으면 1000을, paper white가 그러면 ViewDisplayOutput의 기본값을 쓴다.
ROCKS_RENDERER_API Vec2 FrameGenerationLuminance(float peakNits, float paperWhiteNits) noexcept;

// 장치와 엔진 셰이더가 프레임 생성을 받는가다. 옵션 화면이 이유를 보인다.
enum class FrameGenerationSupport : uint8 {
    Supported,
    // 표시 queue를 따로 둘 수 없다(DeviceFeatures::pacedPresent가 거짓).
    NoPresentQueue,
    // 보간이 쓰는 compute 능력이 없다(OpticalFlow::IsDeviceSupported가 거짓).
    UnsupportedDevice,
    // 엔진 셰이더 집합에 보간 CS가 없다.
    MissingShaders
};

// 지원 여부의 이름이다(로그·옵션 화면, 정적 문자열).
ROCKS_RENDERER_API const char* FrameGenerationSupportName(FrameGenerationSupport support) noexcept;

struct FrameGenerationInputs {
    FrameGenerationSettings settings;
    // UiLaneRenderer::SetWindowPresentMode가 돌려준 값이다. Direct면 생성하지 않는다.
    graphics::SwapChainPresentMode presentMode = graphics::SwapChainPresentMode::Direct;
    // 창의 장면 층과 그 형식이다(FrameInterpolationInputs::sceneColor와 같다). 장면이 없는
    // 프레임이면 null이어도 된다.
    GraphTexture sceneLayer;
    graphics::PixelFormat sceneLayerFormat = graphics::PixelFormat::RGBA16Float;
    IntVec2 windowSize;
    // 창이 지금 쓰는 색 공간이다(UiLaneRenderer::UpdateWindowOutput). 밝기 범위를 정한다.
    graphics::SwapChainColorSpace colorSpace = graphics::SwapChainColorSpace::Srgb;
    // 이 창에 이번 프레임에 그린 장면들의 출력과 view 결과다(Renderer::Views). 표시 대상에 쓴
    // view(RendererSceneOutput::displayed)만 센다.
    Span<const RendererSceneOutput> sceneOutputs;
    Span<const RenderViewResult> views;
    // 장치 형식의 Ready 엔진 셰이더 집합이다.
    ShaderSet* engineShaders = nullptr;
};

struct FrameGenerationResult {
    // 생성 프레임의 장면 층이다(창 크기 RGBA16Float). 생성하지 않았으면 null이다.
    GraphTexture color;
    FrameGenerationSkipReason reason = FrameGenerationSkipReason::Disabled;
};

struct FrameGenerationStatistics {
    // 보간 pass를 넣은 프레임 수다. 그 뒤에 실행하지 못한 프레임도 들어 있다.
    uint64 generated = 0;
    // 이유마다 생성하지 않은 프레임 수다. None과 Disabled는 늘 0이다.
    uint64 skipped[static_cast<usize>(FrameGenerationSkipReason::Count)] = {};
};

// 창 하나의 프레임 생성이다. 부수기 전에 Close하고 반납 목록을 모두 넘긴다.
class ROCKS_RENDERER_API FrameGeneration final {
public:
    // 프레임을 하나도 생성하지 못하고 이만큼 실패하면 멈춘다(SelectPresentMode가 Direct를 준다).
    static constexpr uint32 FailureLimit = 3;

    // allocator는 객체보다 오래 산다.
    explicit FrameGeneration(Allocator& allocator) noexcept;
    ~FrameGeneration() = default;

    FrameGeneration(const FrameGeneration&) = delete;
    FrameGeneration& operator=(const FrameGeneration&) = delete;

    // 쓸 수 있는가와 없는 이유다. 앞의 이유부터 본다.
    static FrameGenerationSupport QueryCaps(const graphics::DeviceCaps& caps,
                                            const ShaderSet& engineShaders) noexcept;

    // 창에 청할 표시 방식이다. 설정이 켬이고 쓸 수 있으면 Paced다. 켰는데 쓸 수 없으면 Direct를
    // 주고 Warning을 이유마다 한 번 남긴다. 생성에 성공한 프레임 없이 FailureLimit번 실패했으면
    // 설정을 껐다 켜거나 셰이더 집합이 바뀔 때까지 Direct다. 화면이 계속 나오게 하려는 것이다.
    graphics::SwapChainPresentMode
    SelectPresentMode(const graphics::DeviceCaps& caps, const ShaderSet& engineShaders,
                      const FrameGenerationSettings& settings) noexcept;

    // 이번 프레임을 판정하고, 생성하면 보간 pass를 넣는다. 장면과 후처리 pass 뒤, 창 합성 앞에
    // 부른다. 이력을 버리는 이유면 이력을 놓는다. 실패하면 이 그래프는 실행하면 안 된다(이력은
    // 이미 놓았다. FinishFrame(false)를 불러도 된다). 실패: FrameInterpolation::AddPasses의 오류.
    Result<FrameGenerationResult> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                            const FrameGenerationInputs& inputs) noexcept;

    // 이번 프레임의 그래프를 실행한 뒤(또는 버린 뒤)에 부른다. executed가 거짓이면 이력이 쓰이지
    // 않은 텍스처를 가리키므로 놓고 실패로 센다. 생성한 프레임이 성공하면 센 것을 지운다. 이력만
    // 쌓은 프레임의 성공은 세던 수를 그대로 둔다. 이번에 pass를 넣지 않았으면 아무 일도 없다.
    void FinishFrame(bool executed) noexcept;

    // 이력만 놓는다. 창이 Direct라 장면 층이 없는 프레임은 AddPasses를 부르지 않으므로 호스트가
    // 대신 부른다. 부르지 않으면 끈 동안에도 창 크기 텍스처가 남고, 다시 켠 첫 프레임이 끄기 전
    // 그림과 섞인다. 이력이 없으면 아무 일도 없다.
    void ReleaseHistory() noexcept;

    // 이력과 연 셰이더를 놓는다. 셰이더 집합을 부수기 전에 부른다.
    void Close() noexcept;

    // 놓은 텍스처를 retired 뒤에 옮긴다. 메모리가 모자라면 남은 것은 다음 호출이 옮긴다.
    void TakeRetiredHandles(Array<RenderHandle>& retired) noexcept;

    const FrameGenerationStatistics& Statistics() const noexcept {
        return statistics_;
    }

private:
    // 창에 그린 view 수와, 하나일 때 그 출력과 view 결과다.
    struct DisplayedView {
        const RendererSceneOutput* output = nullptr;
        const RenderViewResult* view = nullptr;
        uint32 count = 0;
    };

    static DisplayedView FindDisplayedView(const FrameGenerationInputs& inputs) noexcept;
    static FrameGenerationFacts MakeFacts(const FrameGenerationInputs& inputs,
                                          const DisplayedView& displayed) noexcept;

    FrameGenerationResult Skip(FrameGenerationSkipReason reason) noexcept;

    FrameInterpolation interpolation_;
    FrameGenerationHistory history_;
    FrameGenerationStatistics statistics_;
    // 셰이더 집합이 바뀌면 실패와 Warning을 잊는다.
    uint64 shaderEpoch_ = 0;
    uint32 failures_ = 0;
    FrameGenerationSupport warnedSupport_ = FrameGenerationSupport::Supported;
    // 이번 프레임에 이력을 바꾸는 pass를 넣었다.
    bool framePending_ = false;
    // 그 가운데 생성 프레임을 만드는 pass도 넣었다.
    bool frameGenerated_ = false;
    bool multipleViewsWarned_ = false;
};

// 창의 표시 기록(Device::GetPresentStatistics)을 Trace 카운터 frame_generation.pacing_error_ms·
// input_to_present_ms·input_to_display_ms로 낸다. 프레임 생성을 끈 창도 부르면 같은 자로 비교할 수
// 있다. 카운터는 프로세스에 하나씩이므로 주 창에서만 부른다.
ROCKS_RENDERER_API void
TraceWindowPresentStatistics(const graphics::PresentStatistics& statistics) noexcept;

} // namespace rocks::render
