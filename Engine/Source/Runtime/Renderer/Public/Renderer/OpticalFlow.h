#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/UpscalerComputePass.h>
#include <RendererShaders/OpticalFlowShaderTypes.h>
#include <ShaderCore/ShaderType.h>

// 프레임 생성이 쓰는 optical flow다(Docs/Design/Renderer 57.5절 FG1b, FidelityFX v1.1.4
// ffx_opticalflow.cpp dispatch를 Rocks 렌더 그래프로 다시 쓴 것). 이번 창 색과 앞 프레임의 창
// 색에서 8×8 픽셀 블록마다의 움직임과 장면이 바뀌었는지를 구한다. 셰이더는 엔진 CS 일곱
// 개(OpticalFlow*Compute)다.
//
// 사용 예(창마다 이력 하나, pass 묶음은 렌더러에 하나):
//   if (!OpticalFlow::IsSupported(device.Caps(), engineShaders)) { ... 프레임 생성을 끈다 ... }
//   OpticalFlow flow(allocator);
//   OpticalFlowHistory history(allocator);
//   // 프레임마다:
//   OpticalFlowInputs inputs;
//   inputs.color = windowColor;
//   inputs.size = windowSize;
//   inputs.engineShaders = &engineShaders;
//   auto result = flow.AddPasses(graph, cache, history, inputs);
//   if (result) { ... result.Value().flow를 보간 pass가 읽는다 ... }
//   // 창이 닫히거나 프레임 생성을 끌 때:
//   history.Release();
//   history.TakeRetiredHandles(retired);   // 호출자가 렌더 lane에 Retire한다
//
// 스레드: 모두 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

// 창의 한 변이 이보다 작으면 pyramid 일곱 단을 만들 수 없다.
inline constexpr int32 OpticalFlowMinimumSize = 64;

// 크기 하나의 dispatch 계획이다(AddPasses가 쓰고 시험이 본다). 배열의 번호는 pyramid 단계다(0이
// 가장 곱다).
struct OpticalFlowPlan {
    // 단계의 움직임 텍스처 크기(블록 수)다. 0단은 ⌈창 ÷ 8⌉, 그 뒤는 앞 단계의 ⌈절반⌉이다.
    IntVec2 flowSize[OpticalFlowLevelCount];
    ComputeGroupCount luma;
    ComputeGroupCount pyramid;
    ComputeGroupCount histogram;
    ComputeGroupCount sceneChange;
    ComputeGroupCount search[OpticalFlowLevelCount];
    ComputeGroupCount filter[OpticalFlowLevelCount];
    // upscale[L]은 L단의 움직임으로 L − 1단의 예측을 쓴다. 0단은 하지 않는다(그룹 수 0).
    ComputeGroupCount upscale[OpticalFlowLevelCount];
};

// size의 계획이다. 한 변이 OpticalFlowMinimumSize보다 작으면 InvalidArgument다.
ROCKS_RENDERER_API Result<OpticalFlowPlan> MakeOpticalFlowPlan(IntVec2 size) noexcept;

// 한 프레임의 입력이다.
struct OpticalFlowInputs {
    // 창 색이다. 선형 sRGB 원색이고 SDR은 1.0이 paper white, scRGB는 1.0이 80 nit다. HUD를 그린
    // 뒤의 색을 넣어도 된다.
    GraphTexture color;
    // 창 크기(픽셀)다. color의 (0, 0)부터 이 범위를 읽는다.
    IntVec2 size;
    // OpticalFlowTransferSdr 또는 OpticalFlowTransferScRgb다.
    uint32 transferFunction = OpticalFlowTransferSdr;
    // (최소, 최대) 휘도(nit)다. scRGB만 쓰고, 최대가 최소보다 커야 한다.
    Vec2 luminance;
    // 참이면 이력을 버리고 다시 시작한다(카메라 cut, 건너뛴 프레임).
    bool reset = false;
    // 장치 형식의 Ready 엔진 셰이더 집합이다.
    ShaderSet* engineShaders = nullptr;
};

// 한 프레임의 출력이다. 두 텍스처는 같은 그래프 안에서만 읽는다.
struct OpticalFlowResult {
    // 블록마다의 움직임이다(RG16Sint, 이번 → 앞, 창 픽셀, flowSize 크기).
    GraphTexture flow;
    // 장면 바뀜이다(R32Uint 3×1 — OpticalFlowSceneChange*Slot).
    GraphTexture sceneChange;
    IntVec2 flowSize;
    // 이력을 비운 뒤의 프레임 번호다. OpticalFlowWarmupFrames에서 더 커지지 않으며, 그보다
    // 작으면 움직임이 모두 0이다.
    uint32 frameIndex = 0;
};

// 창 하나의 이력이다(앞 프레임의 luma pyramid·히스토그램과 장면 바뀜 기록). 놓은 텍스처는
// TakeRetiredHandles로 넘기며, 부수기 전에 Release하고 모두 넘겨야 한다.
class ROCKS_RENDERER_API OpticalFlowHistory final {
public:
    // allocator는 반납 목록이 쓴다(이력보다 오래 산다).
    explicit OpticalFlowHistory(Allocator& allocator) noexcept;
    ~OpticalFlowHistory();

    OpticalFlowHistory(const OpticalFlowHistory&) = delete;
    OpticalFlowHistory& operator=(const OpticalFlowHistory&) = delete;

    // 이력을 비우고 텍스처를 반납 목록에 넣는다. 다음 AddPasses는 처음부터 다시 쌓는다.
    void Release() noexcept;

    // 반납 목록을 retired 뒤에 옮긴다. 메모리가 모자라면 남은 것은 다음 호출이 옮긴다.
    void TakeRetiredHandles(Array<RenderHandle>& retired) noexcept;

    // 가진 텍스처가 없는가다(반납 목록은 세지 않는다).
    bool IsEmpty() const noexcept;

private:
    friend class OpticalFlow;

    // 이번 프레임에 쓰는 짝과 앞 프레임의 짝이다.
    static constexpr uint32 PairCount = 2;

    RenderHandle luma_[PairCount];
    RenderHandle histogram_[PairCount];
    RenderHandle sceneChange_;
    Array<RenderHandle> retired_;
    IntVec2 size_;
    uint32 transferFunction_ = OpticalFlowTransferSdr;
    // scRGB의 휘도 범위다. 바뀌면 앞 luma와 밝기 배율이 달라 비교할 수 없다.
    Vec2 luminance_;
    // 다음 프레임이 쓸 짝의 번호와 프레임 번호다.
    uint32 writeIndex_ = 0;
    uint32 frameIndex_ = 0;
};

// optical flow pass 묶음이다. 엔진 셰이더 집합에서 CS를 열어 갖고 있고 창의 이력은 갖지 않는다.
class ROCKS_RENDERER_API OpticalFlow final {
public:
    // allocator는 자원 지도가 쓴다(객체보다 오래 산다). searchType은 블록 검색 CS다 — 시험이
    // groupshared 경로를 강제한 같은 파라미터의 CS로 바꿔 결과를 비교한다.
    explicit OpticalFlow(Allocator& allocator, const shader::ShaderTypeName& searchType =
                                                   OpticalFlowSearchComputeType) noexcept;
    ~OpticalFlow();

    OpticalFlow(const OpticalFlow&) = delete;
    OpticalFlow& operator=(const OpticalFlow&) = delete;

    // 장치와 엔진 셰이더 집합이 optical flow를 돌릴 수 있는가다: compute, 확장 storage image 형식,
    // 범위 view가 있고 집합에 항목이 있어야 한다(D3D11·GLES 형식은 항목이 없다).
    static bool IsSupported(const graphics::DeviceCaps& caps,
                            const ShaderSet& engineShaders) noexcept;

    // 그 가운데 장치 조건만 본다. 셰이더가 없는 것과 가려 알릴 때 쓴다.
    static bool IsDeviceSupported(const graphics::DeviceCaps& caps) noexcept;

    // 한 프레임의 pass를 넣는다. 창 크기나 전달 함수, scRGB의 휘도 범위가 바뀌었으면 이력을 버리고
    // 다시 시작한다. 실패하면 이 그래프는 실행하면 안 된다. 그래프의 Execute가 실패하면 호출자가
    // history.Release를 부른다(이력이 쓰이지 않은 텍스처를 가리킨다). 실패: 입력 누락·모르는 전달
    // 함수·틀린 휘도·작은 창 InvalidArgument, 집합에 항목 없음 NotFound(쿠킹 누락), 메모리·
    // 파이프라인·그래프 실패는 그 오류다(모두 Log Error).
    Result<OpticalFlowResult> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                        OpticalFlowHistory& history,
                                        const OpticalFlowInputs& inputs) noexcept;

    // 연 CS를 놓는다. 셰이더 집합을 부수기 전에 부른다.
    void Reset() noexcept;

private:
    static constexpr uint32 PassCount = 7;

    Result<void> OpenShaders(ShaderSet& set) noexcept;

    Allocator* allocator_ = nullptr;
    const shader::ShaderTypeName* searchType_ = nullptr;
    ShaderSet* set_ = nullptr;
    uint64 epoch_ = 0;
    UpscalerComputePass passes_[PassCount];
    bool missingShadersLogged_ = false;
};

} // namespace rocks::render
