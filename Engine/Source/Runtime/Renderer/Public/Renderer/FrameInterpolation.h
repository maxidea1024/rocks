#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/OpticalFlow.h>
#include <Renderer/UpscalerComputePass.h>
#include <Renderer/UpscalerInputPasses.h>
#include <RendererShaders/FrameInterpolationShaderTypes.h>

// 프레임 생성의 보간이다(Docs/Design/Renderer 57.5절 FG2, FidelityFX v1.1.4
// ffx_frameinterpolation.cpp dispatch를 Rocks 렌더 그래프로 다시 쓴 것). 앞 프레임과 이번 프레임의
// 장면 층(UI를 그리기 전의 창 색)에서 두 프레임 가운데 시각의 장면 층을 만든다. optical flow도
// 여기서 함께 돌린다. 만든 그림을 언제 내보내는지는 호출자가 정한다.
//
// 사용 예(창마다 이력 하나, pass 묶음은 렌더러에 하나):
//   if (!FrameInterpolation::IsSupported(device.Caps(), engineShaders)) { ... 기능을 끈다 ... }
//   FrameInterpolation interpolation(allocator);
//   FrameGenerationHistory history(allocator);
//   // 프레임마다:
//   FrameInterpolationInputs inputs;
//   inputs.sceneColor = sceneLayer;
//   inputs.windowSize = windowSize;
//   inputs.sceneRectSize = windowSize;
//   inputs.depth = sceneDepth;
//   inputs.velocity = sceneVelocity;
//   inputs.renderSize = view.renderSize;
//   ... 카메라 값과 engineShaders를 채운다 ...
//   auto result = interpolation.AddPasses(graph, cache, history, inputs);
//   if (result && !result.Value().color.IsNull()) { ... 생성 프레임에 UI를 합친다 ... }
//   // 창이 닫히거나 프레임 생성을 끌 때:
//   history.Release();
//   history.TakeRetiredHandles(retired);   // 호출자가 렌더 lane에 Retire한다
//
// 스레드: 모두 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

// 렌더 크기의 한 변이 이보다 작으면 보간하지 않는다(픽셀 pass의 묶음 하나).
inline constexpr int32 FrameInterpolationMinimumRenderSize = 8;

// pyramid 하나를 만드는 계획이다. 0단은 원본의 절반이고, 여섯 단계가 넘으면 두 번에 나눠 만든다.
struct FrameInterpolationPyramidPlan {
    IntVec2 size;
    uint32 levels = 0;
    uint32 firstLevels = 0;
    ComputeGroupCount first;
    // 둘째 dispatch의 단계 수다(0이면 돌리지 않는다).
    uint32 secondLevels = 0;
    ComputeGroupCount second;
};

// 크기 한 벌의 dispatch 계획이다(AddPasses가 쓰고 시험이 본다).
struct FrameInterpolationPlan {
    // optical flow field의 크기다. FFX1처럼 창 ÷ 블록의 버림이다.
    IntVec2 flowSize;
    ComputeGroupCount render;
    ComputeGroupCount window;
    ComputeGroupCount flow;
    // 게임 움직임 field(렌더 크기)와 채움 색(창 크기)의 pyramid다.
    FrameInterpolationPyramidPlan motionPyramid;
    FrameInterpolationPyramidPlan fillPyramid;
};

// 계획을 만든다. 창의 한 변이 OpticalFlowMinimumSize보다 작거나 렌더 크기의 한 변이
// FrameInterpolationMinimumRenderSize보다 작으면 InvalidArgument다.
ROCKS_RENDERER_API Result<FrameInterpolationPlan>
MakeFrameInterpolationPlan(IntVec2 renderSize, IntVec2 windowSize) noexcept;

// 생성 프레임 자리에 그리는 그림이다(render.frame_generation.visualize).
enum class FrameInterpolationView : uint32 {
    // 보간한 장면이다.
    Scene,
    // 가운데 시각의 움직임이다(회색이면 멈춤, 파란 자리는 둘레에서 채운 값).
    Motion,
    // 가림 마스크다(빨강 앞 프레임, 초록 이번 프레임에서 보임, 검정은 채우는 자리).
    Disocclusion
};

// 한 프레임의 입력이다.
struct FrameInterpolationInputs {
    // 이번 프레임의 장면 층이다. windowSize 크기이고 읽으면 선형 sRGB 원색이다(1.0이 paper white).
    // 다음 프레임을 위해 이력에 복사하므로 sceneColorFormat은 그 텍스처의 형식과 같아야 한다:
    // RGBA8UnormSrgb(SDR view의 표시 형식) 또는 RGBA16Float(HDR·선형 출력).
    GraphTexture sceneColor;
    graphics::PixelFormat sceneColorFormat = graphics::PixelFormat::RGBA16Float;
    IntVec2 windowSize;
    // 장면 층에서 장면이 차지하는 사각형이다. 이 밖은 이번 그림을 그대로 낸다.
    IntVec2 sceneRectMin;
    IntVec2 sceneRectSize;
    // 장면 깊이(역 깊이·무한 far)와 velocity다. velocity가 null이면 모든 픽셀의 움직임을 깊이와
    // clipToPrevClip으로 만든다.
    GraphTexture depth;
    GraphTexture velocity;
    // 두 텍스처 안에서 view가 차지하는 사각형이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    Mat4d clipToPrevClip = Mat4d::Identity();
    // near 평면까지의 거리(cm)와 (가로, 세로) 반화각의 tan이다. 모두 0보다 커야 한다.
    float nearPlane = 0.0f;
    Vec2 tanHalfFov;
    // OpticalFlowTransferSdr 또는 OpticalFlowTransferScRgb와 (최소, 최대) 휘도(nit)다. 휘도는
    // scRGB만 쓴다.
    uint32 transferFunction = OpticalFlowTransferSdr;
    Vec2 luminance;
    // 이번 view의 렌즈 왜곡 LUT다(LensDistortionLut). 왜곡이 없으면 null이다.
    GraphTexture lensDistortionLut;
    // 참이면 이력을 버리고 다시 시작한다(카메라 cut, 건너뛴 프레임).
    bool reset = false;
    FrameInterpolationView view = FrameInterpolationView::Scene;
    // 장치 형식의 Ready 엔진 셰이더 집합이다.
    ShaderSet* engineShaders = nullptr;
};

// 한 프레임의 출력이다.
struct FrameInterpolationResult {
    // 앞 프레임과 이번 프레임 가운데의 장면 층이다(windowSize 크기, 늘 RGBA16Float, sceneColor와
    // 같은 뜻의 선형 색, alpha 1). 다시 시작한 프레임은 앞 그림이 없으므로 null이다.
    GraphTexture color;
    // 이번 프레임의 optical flow다.
    OpticalFlowResult flow;
};

// 창 하나의 이력이다(앞 프레임의 장면 층과 optical flow 이력). 놓은 텍스처는 TakeRetiredHandles로
// 넘기며, 부수기 전에 Release하고 모두 넘겨야 한다.
class ROCKS_RENDERER_API FrameGenerationHistory final {
public:
    // allocator는 반납 목록이 쓴다(이력보다 오래 산다).
    explicit FrameGenerationHistory(Allocator& allocator) noexcept;
    ~FrameGenerationHistory();

    FrameGenerationHistory(const FrameGenerationHistory&) = delete;
    FrameGenerationHistory& operator=(const FrameGenerationHistory&) = delete;

    // 이력을 비우고 텍스처를 반납 목록에 넣는다. 다음 AddPasses는 생성 프레임 없이 다시 시작한다.
    void Release() noexcept;

    // 반납 목록을 retired 뒤에 옮긴다. 메모리가 모자라면 남은 것은 다음 호출이 옮긴다.
    void TakeRetiredHandles(Array<RenderHandle>& retired) noexcept;

    // 가진 텍스처가 없는가다(반납 목록은 세지 않는다).
    bool IsEmpty() const noexcept;

private:
    friend class FrameInterpolation;

    OpticalFlowHistory flow_;
    RenderHandle sceneColor_;
    // 이력을 비운 뒤의 프레임 수다(R32Uint 1×1). GPU가 세고 장면이 바뀌면 GPU가 0으로 되돌린다.
    RenderHandle frameCount_;
    Array<RenderHandle> retired_;
    IntVec2 windowSize_;
    IntVec2 sceneRectMin_;
    IntVec2 sceneRectSize_;
    uint32 transferFunction_ = OpticalFlowTransferSdr;
    Vec2 luminance_;
    graphics::PixelFormat sceneColorFormat_ = graphics::PixelFormat::RGBA16Float;
    bool lensDistortion_ = false;
};

// 보간 pass 묶음이다. 엔진 셰이더 집합에서 CS를 열어 갖고 있고 창의 이력은 갖지 않는다.
class ROCKS_RENDERER_API FrameInterpolation final {
public:
    // allocator는 자원 지도가 쓴다(객체보다 오래 산다).
    explicit FrameInterpolation(Allocator& allocator) noexcept;
    ~FrameInterpolation();

    FrameInterpolation(const FrameInterpolation&) = delete;
    FrameInterpolation& operator=(const FrameInterpolation&) = delete;

    // 장치와 엔진 셰이더 집합이 프레임을 생성할 수 있는가다. 장치 조건은 optical flow와
    // 같다(OpticalFlow::IsSupported).
    static bool IsSupported(const graphics::DeviceCaps& caps,
                            const ShaderSet& engineShaders) noexcept;

    // 한 프레임의 pass를 넣는다. 이력이 없거나 창 크기·장면 사각형·장면 층의 형식·전달 함수·렌즈
    // 왜곡 여부가 바뀌었으면 생성 프레임 없이 이력만 쌓는다(결과의 color가 null). 실패하면 이
    // 그래프는 실행하면 안 된다. 그래프의 Execute가 실패하면 호출자가 history.Release를
    // 부른다(이력이 쓰이지 않은 텍스처를 가리킨다). 실패: 입력 누락·틀린 크기나 카메라 값·모르는
    // 형식이나 전달 함수 InvalidArgument, 집합에 항목 없음 NotFound(쿠킹 누락),
    // 메모리·파이프라인·그래프 실패는 그 오류다(모두 Log Error).
    Result<FrameInterpolationResult> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                               FrameGenerationHistory& history,
                                               const FrameInterpolationInputs& inputs) noexcept;

    // 연 CS를 놓는다. 셰이더 집합을 부수기 전에 부른다.
    void Reset() noexcept;

private:
    static constexpr uint32 PassCount = 11;

    Result<void> OpenShaders(ShaderSet& set) noexcept;

    // optical flow 뒤의 pass와 이력 갱신이다. reset이면 이력만 새로 쌓는다.
    Result<FrameInterpolationResult>
    AddHistoryPasses(RenderGraph& graph, PipelineCache& cache, FrameGenerationHistory& history,
                     const FrameInterpolationInputs& inputs, const FrameInterpolationPlan& plan,
                     const OpticalFlowResult& flow, bool reset) noexcept;

    // 앞 그림이 있을 때의 pass 열이다. 생성 프레임의 장면 층을 돌려준다.
    Result<GraphTexture> AddInterpolation(RenderGraph& graph, PipelineCache& cache,
                                          const FrameInterpolationInputs& inputs,
                                          const FrameInterpolationPlan& plan,
                                          const OpticalFlowResult& flow, GraphTexture previousColor,
                                          GraphTexture frameCount) noexcept;

    Allocator* allocator_ = nullptr;
    ShaderSet* set_ = nullptr;
    uint64 epoch_ = 0;
    OpticalFlow opticalFlow_;
    UpscalerInputPasses inputPasses_;
    UpscalerComputePass passes_[PassCount];
    bool missingShadersLogged_ = false;
};

} // namespace rocks::render
