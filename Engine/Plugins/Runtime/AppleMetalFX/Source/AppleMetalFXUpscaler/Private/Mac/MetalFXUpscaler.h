#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/UpscalerInputPasses.h>

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(MetalCommon.h와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Foundation/Foundation.h>
#include <Metal/Metal.h>
#include <MetalFX/MetalFX.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// Apple MetalFX temporal scaler 어댑터다(Docs/Design/Renderer 50.8b절 UP6c). AddPasses는 공용 입력
// pass(motion 준비·반응 mask)와 외부 기록 compute pass(NeverParallel) 하나를 넣어 출력 크기
// RGBA16Float 장면 색을 돌려준다. scaler는 평가 pass가 실제 텍스처 형식을 보고 만든다.
//
// MetalFX는 입력 텍스처가 모두 render 크기이고 원점부터이기를 요구한다. 장면 텍스처가 그보다 크거나
// view 사각형이 원점이 아니면 어댑터 텍스처로 옮겨 넣는다. 깊이는 늘 Depth32Float로 옮긴다(장면
// 깊이는 스텐실이 든 형식이다).
//
// 수명: command buffer가 기록한 Metal 객체를 붙들므로 scaler와 텍스처는 GPU를 기다리지 않고 놓는다.
// 객체는 렌더 lane 스레드 하나에서 쓴다. 장치는 어댑터보다 오래 산다. Objective-C는 수동 참조
// 계산(MRC)이다.
namespace rocks::metalfx {

// Objective-C 객체 참조 하나다(소멸·Reset이 release한다).
template <class T>
class ObjectRef final {
public:
    ObjectRef() noexcept = default;

    ~ObjectRef() {
        Reset();
    }

    ObjectRef(const ObjectRef&) = delete;
    ObjectRef& operator=(const ObjectRef&) = delete;

    // +1 참조를 넘겨받는다(앞의 것은 놓는다).
    void Adopt(T object) noexcept {
        Reset();
        object_ = object;
    }

    void Reset() noexcept {
        [object_ release];
        object_ = nil;
    }

    T Get() const noexcept {
        return object_;
    }

private:
    T object_ = nil;
};

class MetalFXUpscaler final : public render::TemporalUpscalerAdapter {
public:
    MetalFXUpscaler(Allocator& allocator, graphics::Device& device) noexcept;
    ~MetalFXUpscaler() override;

    MetalFXUpscaler(const MetalFXUpscaler&) = delete;
    MetalFXUpscaler& operator=(const MetalFXUpscaler&) = delete;

    // 장치 지원을 판정해 caps를 채운다(공장이 만든 뒤 한 번 부른다).
    void Initialize() noexcept;

    render::TemporalUpscalerMethod Method() const noexcept override;

    // Initialize가 정한 caps다(장치 caps는 보지 않는다 — MetalFX가 판정했다).
    render::UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;

    // caps 비율 범위의 render 크기다(밖이면 InvalidArgument).
    Result<render::UpscalePlan>
    Configure(const render::UpscaleConfig& config) const noexcept override;

    // 입력 pass와 평가 pass를 넣고 출력 크기 장면 색을 돌려준다. 실패: 쓸 수 없는 어댑터
    // Unsupported, 입력 누락·크기 0·view 사각형이 extent 밖·비율 범위 밖 InvalidArgument, 입력
    // pass·그래프 실패는 그 오류다(모두 Log Error). 평가 때 scaler·텍스처를 만들 수 없으면
    // context마다 Error 한 번이고 그 view 출력은 정의되지 않는다(크기가 바뀔 때까지 다시 만들지
    // 않는다).
    Result<render::GraphTexture> AddPasses(render::RenderGraph& graph, render::PipelineCache& cache,
                                           const render::UpscaleInputs& inputs) noexcept override;

    void RetireView(render::ViewId view) noexcept override;
    void RetireSceneView(render::RenderSceneId scene, render::ViewId view) noexcept override;
    void ReleaseAll() noexcept override;
    // MetalFX는 렌더러 handle을 갖지 않는다. 지난 그래프가 가리키던 context를 지운다.
    void TakeRetiredHandles(Array<render::RenderHandle>& retired) noexcept override;

private:
    // (장면, view) context다. 놓을 것(pending_)도 같은 꼴이다.
    struct Context {
        render::RenderSceneId scene;
        render::ViewId view;
        IntVec2 renderSize;
        IntVec2 outputSize;
        // scaler를 만든 입력 형식과 반응 mask 여부다.
        MTLPixelFormat colorFormat = MTLPixelFormatInvalid;
        MTLPixelFormat motionFormat = MTLPixelFormatInvalid;
        MTLPixelFormat outputFormat = MTLPixelFormatInvalid;
        bool hasMask = false;
        ObjectRef<id<MTLFXTemporalScaler>> scaler;
        // MetalFX가 받는 꼴로 옮긴 입력과 출력이다(필요할 때 만든다, scaler를 다시 만들면 놓는다).
        ObjectRef<id<MTLBuffer>> depthTransfer;
        ObjectRef<id<MTLTexture>> depth;
        ObjectRef<id<MTLTexture>> color;
        ObjectRef<id<MTLTexture>> mask;
        ObjectRef<id<MTLTexture>> exposure;
        ObjectRef<id<MTLTexture>> output;
        // 이 세대의 그래프 pass가 가리킨다(그동안 지우지 않는다).
        uint64 queuedGeneration = 0;
        bool queued = false;
        bool openFailed = false;
        bool failureLogged = false;
        // 다음 평가가 이력을 버린다(새 scaler).
        bool reset = true;
    };

    struct Evaluation;
    struct Textures;

    usize FindContext(render::RenderSceneId scene, render::ViewId view) const noexcept;
    void RetireContext(usize index) noexcept;
    void ReleaseFinished() noexcept;
    void Fail(Context& context, const char* what) noexcept;
    // 지금 크기·형식의 scaler를 준비한다. 실패하면 거짓이다(Error는 냈다).
    bool OpenScaler(Context& context, const Evaluation& evaluation,
                    const Textures& textures) noexcept;
    // 크기 size의 Private 텍스처를 ref에 준비한다(있으면 그대로 쓴다). 실패하면 nil이다.
    id<MTLTexture> OwnTexture(ObjectRef<id<MTLTexture>>& ref, MTLPixelFormat format, IntVec2 size,
                              MTLTextureUsage usage) noexcept;
    // 원본을 MetalFX가 받는 꼴로 맞춘다. 그대로 쓸 수 있으면 원본이고 아니면 사각형을 옮긴
    // 어댑터 텍스처다. 실패하면 nil이다.
    id<MTLTexture> FitInput(id<MTLCommandBuffer> commands, id<MTLTexture> source, IntVec2 origin,
                            IntVec2 size, MTLTextureUsage usage,
                            ObjectRef<id<MTLTexture>>& ref) noexcept;
    id<MTLTexture> FitDepth(id<MTLCommandBuffer> commands, Context& context, id<MTLTexture> source,
                            IntVec2 origin) noexcept;
    id<MTLTexture> FitExposure(id<MTLCommandBuffer> commands, Context& context,
                               id<MTLTexture> source) noexcept;
    // 명령을 기록한다. 실패 이유를 돌려준다(성공이면 null).
    const char* Record(id<MTLCommandBuffer> commands, const Evaluation& evaluation,
                       const Textures& textures) noexcept;
    void Evaluate(render::GraphPassContext& pass, const Evaluation& evaluation) noexcept;

    Allocator* allocator_ = nullptr;
    graphics::Device* device_ = nullptr;
    // 엔진 장치가 쥔 객체다(장치가 더 오래 산다).
    id<MTLDevice> metal_ = nil;
    // RGBA32Float 노출의 R을 R16Float로 옮기는 kernel이다.
    ObjectRef<id<MTLComputePipelineState>> exposurePipeline_;
    render::UpscalerCaps caps_;
    // 출력 ÷ render의 최대다.
    float maxScale_ = 1.0f;
    bool unsupportedLogged_ = false;
    // 그래프 세대다(TakeRetiredHandles마다 1 — 지난 그래프는 그 앞에 끝났다).
    uint64 generation_ = 0;
    Array<UniquePtr<Context>> contexts_;
    Array<UniquePtr<Context>> pending_;
    render::UpscalerInputPasses inputPasses_;
};

} // namespace rocks::metalfx
