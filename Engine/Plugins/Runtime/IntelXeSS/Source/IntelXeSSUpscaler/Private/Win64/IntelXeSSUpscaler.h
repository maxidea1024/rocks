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

#include "IntelXeSSApi.h"
#include "IntelXeSSLibrary.h"

// Intel XeSS Super Resolution 어댑터다(Docs/Design/Renderer 50.8절 UP4d — UE XeSS plugin의
// ITemporalUpscaler 자리). 공장(Create)이 라이브러리를 묶고 시험 context로 장치·드라이버 지원을
// 판정한다(쓸 수 없으면 caps supported 거짓). AddPasses는 (장면, view) context를 열고(품질 고르기·
// 초기화) 공용 입력 pass(motion 준비·반응 mask)와 외부 기록 compute pass(NeverParallel) 하나를
// 넣어 출력 크기 RGBA16Float 장면 색을 돌려준다(알파는 1).
//
// 사용 예(플러그인 공장 — TemporalUpscalerRegistry):
//   return IntelXeSSUpscaler::Create(allocator, device, library, &provider);
//
// 수명: context는 (장면, view)마다 하나다. 놓을 context는 GPU가 끝낸 뒤(그 프레임 fence) 지우고,
// ReleaseAll(장치 idle)이 모두 지운다. XeSS는 스레드 안전하지 않다: 객체는 렌더 lane 스레드
// 하나에서 쓴다(공장·AddPasses·NeverParallel pass 실행·해제). 장치는 어댑터보다 오래 산다.
namespace rocks::xess {

class IntelXeSSVulkanExtensions;

class IntelXeSSUpscaler final : public render::TemporalUpscalerAdapter {
public:
    // 어댑터를 만들고 지원을 판정한다. library가 null이거나 열 수 없거나 장치가 D3D12·Vulkan이
    // 아니거나, Vulkan인데 vulkan provider가 null이거나 장치 생성에 XeSS 확장·기능을 켜지
    // 못했거나(VulkanDeviceReady — 50.8절 개정 517), XeSS context를 만들 수 없으면 caps supported
    // 거짓인 어댑터다(사유는 Info 로그). 실패는 할당 실패뿐이다.
    static Result<UniquePtr<render::TemporalUpscalerAdapter>>
    Create(Allocator& allocator, graphics::Device& device, IntelXeSSLibrary* library,
           const IntelXeSSVulkanExtensions* vulkan) noexcept;

    IntelXeSSUpscaler(Allocator& allocator, graphics::Device& device) noexcept;
    ~IntelXeSSUpscaler() override;

    IntelXeSSUpscaler(const IntelXeSSUpscaler&) = delete;
    IntelXeSSUpscaler& operator=(const IntelXeSSUpscaler&) = delete;

    render::TemporalUpscalerMethod Method() const noexcept override;

    // 공장 때 정한 caps다(장치 caps는 보지 않는다 — XeSS가 판정했다).
    render::UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;

    // fraction [1/3, 1]의 render 크기다(밖이면 InvalidArgument).
    Result<render::UpscalePlan>
    Configure(const render::UpscaleConfig& config) const noexcept override;

    // 입력 pass와 평가 pass를 넣고 출력 크기 장면 색을 돌려준다. 실패: 쓸 수 없는 어댑터
    // Unsupported, 입력 누락·크기 0·view 사각형이 extent 밖·비율 범위 밖 InvalidArgument, 입력
    // pass·그래프 실패는 그 오류다(모두 Log Error). context 열기(만들기·품질 범위·초기화) 실패와
    // 기록 때 XeSS 실패는 context마다 Error 한 번이고 평가 pass가 아무것도 쓰지 않는다(그 view
    // 출력은 정의되지 않는다 — 출력 크기·flag가 바뀔 때까지 다시 열지 않는다).
    Result<render::GraphTexture> AddPasses(render::RenderGraph& graph, render::PipelineCache& cache,
                                           const render::UpscaleInputs& inputs) noexcept override;

    void RetireView(render::ViewId view) noexcept override;
    void RetireSceneView(render::RenderSceneId scene, render::ViewId view) noexcept override;
    void ReleaseAll() noexcept override;
    // XeSS는 렌더러 handle을 갖지 않는다. GPU가 끝낸 옛 context를 지운다.
    void TakeRetiredHandles(Array<render::RenderHandle>& retired) noexcept override;

private:
    // (장면, view) context다. 놓을 것(pending_)도 같은 꼴이다.
    struct Context {
        render::RenderSceneId scene;
        render::ViewId view;
        IntVec2 outputSize;
        uint32 flags = 0;
        xess_quality_settings_t quality = XESS_QUALITY_SETTING_QUALITY;
        // 고른 품질의 입력 범위다(xessGetOptimalInputResolution — 밖이면 다시 연다).
        IntVec2 minInput;
        IntVec2 maxInput;
        xess_context_handle_t handle = nullptr;
        // 마지막으로 context를 기록한 pass 때의 마지막 제출 지점이다(그 프레임 제출이 이보다 크다).
        graphics::GpuFencePoint lastUse;
        bool used = false;
        // 기록을 기다리는 pass가 있다(그동안 지우지 않는다). queuedGeneration이 지금 세대와 다르면
        // 그 그래프는 이미 끝났거나 버려졌다(pass가 돌지 않았어도 기다리지 않는다).
        bool queued = false;
        uint64 queuedGeneration = 0;
        // 다음 평가가 이력을 버린다(새 context).
        bool reset = true;
        // 이 출력 크기·flag로 열기가 실패했다(바뀔 때까지 다시 열지 않는다).
        bool openFailed = false;
        // 이 출력 크기·flag의 실패 Error를 냈다(바뀌면 다시 낸다).
        bool failureLogged = false;
        // 최적 render 크기 Warning을 낸 품질 비트다(XeSS 품질 값 − 100).
        uint32 warnedQualities = 0;
    };

    struct Evaluation;

    void Initialize(IntelXeSSLibrary* library, const IntelXeSSVulkanExtensions* vulkan) noexcept;
    xess_result_t CreateHandle(xess_context_handle_t& handle) noexcept;
    void OpenContext(Context& context, IntVec2 renderSize) noexcept;
    usize FindContext(render::RenderSceneId scene, render::ViewId view) const noexcept;
    void RetireContext(usize index) noexcept;
    void RetireHandle(Context& context) noexcept;
    void ReleaseFinished() noexcept;
    void DestroyHandle(xess_context_handle_t handle) noexcept;
    // context마다 Error 한 번이다(code는 XeSS 결과 또는 Rocks 오류 값).
    void Fail(Context& context, const char* what, int32 code) noexcept;
    void Evaluate(render::GraphPassContext& pass, const Evaluation& evaluation) noexcept;

    Allocator* allocator_ = nullptr;
    graphics::Device* device_ = nullptr;
    graphics::NativeDevice native_;
    IntelXeSSFunctions functions_;
    render::UpscalerCaps caps_;
    bool unsupportedLogged_ = false;
    // 그래프 세대다(TakeRetiredHandles마다 1 — 지난 그래프는 그 앞에 끝났다).
    uint64 generation_ = 0;
    Array<UniquePtr<Context>> contexts_;
    Array<UniquePtr<Context>> pending_;
    render::UpscalerInputPasses inputPasses_;
};

} // namespace rocks::xess
