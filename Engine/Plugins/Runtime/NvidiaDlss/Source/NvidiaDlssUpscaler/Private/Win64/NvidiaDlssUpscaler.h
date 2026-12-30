#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Graphics/NativeInterop.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/UpscalerInputPasses.h>

#include "NvidiaDlssApi.h"
#include "NvidiaDlssSettings.h"

// NVIDIA DLSS Super Resolution 어댑터다(Docs/Design/Renderer 50.7절 UP3d — UE DLSS plugin의
// ITemporalUpscaler 자리). 공장(Create)이 NGX를 렌더러 장치로 열고(Init_with_ProjectID·
// GetCapabilityParameters) 쓸 수 없으면 caps supported 거짓으로 알린다. AddPasses는 공용 입력
// pass(motion 준비·반투명 bias mask)를 넣고 외부 기록 compute pass(NeverParallel) 하나에서
// feature를 만들고 평가해 출력 크기 RGBA16Float 장면 색을 돌려준다(알파는 옮기지 않는다).
//
// 사용 예(플러그인 공장 — TemporalUpscalerRegistry):
//   return NvidiaDlssUpscaler::Create(allocator, device, identity);
//
// 수명: feature는 (장면, view)마다 하나다. 놓을 feature는 GPU가 끝낸 뒤(그 프레임 fence) 놓고,
// ReleaseAll(장치 idle)이 모두 놓은 뒤 NGX를 닫는다. 객체는 렌더러 스레드 하나에서 쓴다. 장치는
// 어댑터보다 오래 산다.
namespace rocks::dlss {

class NvidiaDlssUpscaler final : public render::TemporalUpscalerAdapter {
public:
    // 어댑터를 만들고 NGX를 연다. identity가 null이거나 비었거나 장치·NGX가 DLSS를 못 쓰면 caps
    // supported 거짓인 어댑터다(사유는 Info 로그). 실패는 할당 실패뿐이다.
    static Result<UniquePtr<render::TemporalUpscalerAdapter>>
    Create(Allocator& allocator, graphics::Device& device,
           const NvidiaDlssIdentity* identity) noexcept;

    NvidiaDlssUpscaler(Allocator& allocator, graphics::Device& device) noexcept;
    ~NvidiaDlssUpscaler() override;

    NvidiaDlssUpscaler(const NvidiaDlssUpscaler&) = delete;
    NvidiaDlssUpscaler& operator=(const NvidiaDlssUpscaler&) = delete;

    render::TemporalUpscalerMethod Method() const noexcept override;

    // 공장 때 정한 caps다(장치 caps는 보지 않는다 — NGX가 판정했다).
    render::UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;

    // fraction [1/3, 1]의 render 크기다(밖이면 InvalidArgument).
    Result<render::UpscalePlan>
    Configure(const render::UpscaleConfig& config) const noexcept override;

    // 입력 pass와 평가 pass를 넣고 출력 크기 장면 색을 돌려준다. 실패: 쓸 수 없는 어댑터
    // Unsupported, 입력 누락·크기 0·view 사각형이 extent 밖·비율 범위 밖 InvalidArgument, 입력
    // pass·그래프 실패는 그 오류다(모두 Log Error). 기록 때 NGX 실패는 그 pass가 아무것도 쓰지 않고
    // context마다 Error 한 번이다.
    Result<render::GraphTexture> AddPasses(render::RenderGraph& graph, render::PipelineCache& cache,
                                           const render::UpscaleInputs& inputs) noexcept override;

    void RetireView(render::ViewId view) noexcept override;
    void RetireSceneView(render::RenderSceneId scene, render::ViewId view) noexcept override;
    void ReleaseAll() noexcept override;
    // DLSS는 렌더러 handle을 갖지 않는다. GPU가 끝낸 옛 feature를 놓는다.
    void TakeRetiredHandles(Array<render::RenderHandle>& retired) noexcept override;

private:
    // (장면, view) feature다. 놓을 것(pending_)도 같은 꼴이다.
    struct Context {
        render::RenderSceneId scene;
        render::ViewId view;
        IntVec2 maxRenderSize;
        IntVec2 outputSize;
        NVSDK_NGX_PerfQuality_Value quality = NVSDK_NGX_PerfQuality_Value_MaxQuality;
        int32 flags = 0;
        render::DlssModel model = render::DlssModel::Auto;
        NVSDK_NGX_Handle* handle = nullptr;
        // 마지막으로 feature를 기록한 pass 때의 마지막 제출 지점이다(그 프레임 제출이 이보다 크다).
        graphics::GpuFencePoint lastUse;
        bool used = false;
        // 기록을 기다리는 pass가 있다(그동안 놓지 않는다). queuedGeneration이 지금 세대와 다르면
        // 그 그래프는 이미 끝났거나 버려졌다(pass가 돌지 않았어도 기다리지 않는다).
        bool queued = false;
        uint64 queuedGeneration = 0;
        // 다음 평가가 이력을 버린다(새 feature).
        bool reset = true;
        // 이 key(최대 render 크기·출력·품질·flag)로 feature 만들기가 실패했다(key가 바뀔 때까지
        // 다시 만들지 않는다 — 50.7절 실패 규칙).
        bool createFailed = false;
        // 이 key의 실패 Error를 냈다(key가 바뀌면 다시 낸다).
        bool failureLogged = false;
        // 최적 render 크기 Warning을 낸 품질 값 비트다.
        uint32 warnedQualities = 0;
    };

    struct Evaluation;

    void Initialize(const NvidiaDlssIdentity* identity) noexcept;
    void Shutdown() noexcept;
    usize FindContext(render::RenderSceneId scene, render::ViewId view) const noexcept;
    void RetireContext(usize index) noexcept;
    void RetireFeature(Context& context) noexcept;
    void ReleaseFinished() noexcept;
    void ReleaseFeature(NVSDK_NGX_Handle* handle) noexcept;
    void WarnOptimalSize(Context& context, IntVec2 renderSize) noexcept;
    void Evaluate(render::GraphPassContext& pass, const Evaluation& evaluation) noexcept;

    Allocator* allocator_ = nullptr;
    graphics::Device* device_ = nullptr;
    graphics::NativeDevice native_;
    // NGX가 초기화 뒤에도 기능 경로를 읽을 수 있어 신원과 공통 정보를 어댑터가 갖는다(자기 칸을
    // 가리킨다 — 어댑터는 옮기지 않는다).
    NvidiaDlssIdentity identity_;
    const wchar_t* featurePath_ = nullptr;
    NVSDK_NGX_FeatureCommonInfo featureInfo_{};
    NVSDK_NGX_Parameter* parameters_ = nullptr;
    render::UpscalerCaps caps_;
    bool initialized_ = false;
    bool unsupportedLogged_ = false;
    // 그래프 세대다(TakeRetiredHandles마다 1 — 지난 그래프는 그 앞에 끝났다).
    uint64 generation_ = 0;
    Array<UniquePtr<Context>> contexts_;
    Array<UniquePtr<Context>> pending_;
    render::UpscalerInputPasses inputPasses_;
};

} // namespace rocks::dlss
