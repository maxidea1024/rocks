#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/PostSuperResolutionSettings.h>
#include <Renderer/SuperResolutionHistory.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/UpscalerComputePass.h>

// 엔진의 temporal super resolution이다(Docs/Design/Renderer 54.2절 TS2 — UE 5.8 TSR). 셰이더는
// SuperResolution*Compute 아홉이고, 계수는 TemporalSuperResolutionMath, 이력 수명 판단은
// SuperResolutionHistory가 정한다. render 사각형의 HDR 장면 색·깊이·velocity를 받아 출력 크기
// RGBA16Float 장면 색을 돌려준다.
//
// 사용 예(렌더러 Open 뒤):
//   auto made = UniquePtr<render::SuperResolutionUpscaler>::TryMake(
//       allocator, allocator, device.Caps().limits.textureSize2D, &shaders);
//   if (made) {
//       (void)gpu.SetTemporalUpscalerAdapter(device.Caps(), Move(made.Value()));
//   }
//
// 수명: 이력은 (장면, view)마다 두 벌이고, 되살리기(54.4절)를 켜면 남기는 수만큼 더 있다. 그래프가
// 만들어 export하고 다음 프레임에 import한다.
// 놓은 handle은 TakeRetiredHandles로 넘긴다. 객체는 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

// 여는 CS와 순열이다. 순열이 있는 다섯은 번호가 이어진다(…First + 순열 번호).
inline constexpr uint32 SuperResolutionDilatePermutationCount = 2;
inline constexpr uint32 SuperResolutionGuidePermutationCount = 8;
inline constexpr uint32 SuperResolutionFlickerPermutationCount = 2;
inline constexpr uint32 SuperResolutionRejectPermutationCount = 16;
inline constexpr uint32 SuperResolutionUpdatePermutationCount = 4;
inline constexpr uint32 SuperResolutionVisualizePermutationCount = 2;

enum class SuperResolutionPass : uint32 {
    DilateVelocityFirst = 0,
    DecimateHistoryFirst = DilateVelocityFirst + SuperResolutionDilatePermutationCount,
    DetectThinGeometry = DecimateHistoryFirst + SuperResolutionGuidePermutationCount,
    MeasureFlickerFirst,
    RejectShadingFirst = MeasureFlickerFirst + SuperResolutionFlickerPermutationCount,
    SpatialAntiAliasing = RejectShadingFirst + SuperResolutionRejectPermutationCount,
    UpdateHistoryFirst,
    ResolveHistory = UpdateHistoryFirst + SuperResolutionUpdatePermutationCount,
    // 가시화다: 깜박임을 뺀 나머지, 깜박임.
    VisualizeFirst
};

inline constexpr uint32 SuperResolutionPassCount =
    static_cast<uint32>(SuperResolutionPass::VisualizeFirst) +
    SuperResolutionVisualizePermutationCount;

// 이력 한 벌의 텍스처다.
enum class SuperResolutionTexture : uint32 {
    Color,
    Validity,
    Guide,
    Uncertainty,
    Flicker,
    Coverage
};

inline constexpr uint32 SuperResolutionTextureCount =
    static_cast<uint32>(SuperResolutionTexture::Coverage) + 1;
inline constexpr uint32 SuperResolutionMaxSlotCount = 2 + SuperResolutionMaxPersistentFrames;

// 받는 화면 비율(render ÷ 출력, 축마다)이다.
inline constexpr float SuperResolutionMinFraction = 0.25f;
inline constexpr float SuperResolutionMaxFraction = 2.0f;

class ROCKS_RENDERER_API SuperResolutionUpscaler final : public TemporalUpscalerAdapter {
public:
    // allocator는 어댑터보다 오래 산다. maxTextureSize는 장치의 2D 텍스처 한 변 한도다(이력 200%가
    // 넘으면 100%로 만든다). engineShaders는 장치 형식의 Ready 엔진 셰이더 집합이고 생성 때만
    // 읽는다: 항목이 없으면(GLES) 지원 안 함이다. null이면 장치 능력만 본다(시험).
    explicit SuperResolutionUpscaler(Allocator& allocator, uint32 maxTextureSize,
                                     const ShaderSet* engineShaders = nullptr) noexcept;
    ~SuperResolutionUpscaler() override;

    SuperResolutionUpscaler(const SuperResolutionUpscaler&) = delete;
    SuperResolutionUpscaler& operator=(const SuperResolutionUpscaler&) = delete;

    TemporalUpscalerMethod Method() const noexcept override;

    // compute·확장 storage image 형식·묶음 thread 1024·공유 메모리 32 KB가 있고 엔진 집합에 항목이
    // 있어야 지원이다. 알파 전파와 직교 투영을 받는다.
    UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;

    // 비율 [0.25, 2]의 render 크기다. 밖이거나 출력 크기가 1보다 작으면 InvalidArgument다.
    Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept override;

    // pass를 넣고 출력 크기 장면 색을 돌려준다. 실패: 입력 누락(색·깊이·engineShaders)·크기·
    // 비율·설정이 범위 밖 InvalidArgument, 엔진 집합에 항목 없음 NotFound(쿠킹 누락),
    // 파이프라인·그래프 실패는 그 오류다(모두 Log Error). 실패하면 이력은 그대로다.
    Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                   const UpscaleInputs& inputs) noexcept override;

    void RetireView(ViewId view) noexcept override;
    void RetireSceneView(RenderSceneId scene, ViewId view) noexcept override;
    void ReleaseAll() noexcept override;
    void TakeRetiredHandles(Array<RenderHandle>& retired) noexcept override;

    // 살아 있는 이력 수와 (장면, view)의 지난 프레임 이력 상태다(시험·진단 — 없으면 false).
    usize HistoryCount() const noexcept;
    bool HistoryState(RenderSceneId scene, ViewId view,
                      SuperResolutionHistoryState& state) const noexcept;

private:
    struct Slot {
        SuperResolutionHistoryState state;
        // 쓴 프레임의 카메라다(되살릴 자리를 구한다).
        Vec3d cameraLocation;
        Mat4d translatedWorldToClip = Mat4d::Identity();
        // 쓴 프레임의 렌즈 왜곡이다(54.8절). 색 이력만 왜곡한 화면이고 나머지는 곧은 화면이다.
        LensDistortionPlan lensDistortion;
        RenderHandle textures[SuperResolutionTextureCount];
    };

    // (장면, view) 이력이다. current는 지난 프레임에 쓴 벌이다. 첫 프레임은 벌 1을 읽지 않으므로
    // 1에서 시작한다.
    struct Context {
        RenderSceneId scene;
        ViewId view;
        Slot slots[SuperResolutionMaxSlotCount];
        uint32 current = 1;
        SuperResolutionRetention retention;
        SuperResolutionSequence sequence;
    };

    // 엔진 집합 하나에서 연 CS다.
    struct Shaders {
        ShaderSet* set = nullptr;
        uint64 epoch = 0;
        UpscalerComputePass passes[SuperResolutionPassCount];
    };

    // AddPasses 한 번의 그래프 자원이다(cpp).
    struct Frame;

    Result<void> OpenShaders(ShaderSet& set) noexcept;
    // 장치 자원이 없는 텍스처를 가진 벌을 비운다. 그 벌을 쓴 그래프가 실패한 것이다. 들이려고 하면
    // 이번 그래프도 실패한다(RenderGraph::CanImport).
    void DropLostSlots(const RenderGraph& graph, Context& context) noexcept;
    // 벌의 차례를 처음부터 센다. 지난 프레임의 벌은 1로 옮겨 계속 읽고, 남는 벌은 놓는다.
    void RestartSequence(Context& context, const SuperResolutionRetention& retention) noexcept;
    // 벌의 텍스처를 가져온다. 없거나 쓰지 않는 자리는 frame.black이다. names는 그래프 이름이다.
    Result<void> ImportSlot(RenderGraph& graph, const Slot& slot, const Frame& frame,
                            const char* const (&names)[SuperResolutionTextureCount],
                            GraphTexture (&textures)[SuperResolutionTextureCount]) const noexcept;
    Result<void> CreateTextures(RenderGraph& graph, const Slot& write, Frame& frame) const noexcept;
    // 이력을 쓴 프레임의 왜곡 LUT다. 이번과 같으면 이번 것, 왜곡하지 않았으면 검정이다.
    Result<GraphTexture> SlotLut(RenderGraph& graph, PipelineCache& cache,
                                 const UpscaleInputs& inputs, const LensDistortionPlan& plan,
                                 const Frame& frame) const noexcept;
    Result<void> AddShadingPasses(RenderGraph& graph, PipelineCache& cache,
                                  const UpscaleInputs& inputs, Frame& frame) const noexcept;
    Result<GraphTexture> AddHistoryPasses(RenderGraph& graph, PipelineCache& cache,
                                          const UpscaleInputs& inputs, Frame& frame) const noexcept;
    // 안쪽 값을 output의 밝기에 색으로 곱한 새 텍스처다(54.9절).
    Result<GraphTexture> AddVisualizationPasses(RenderGraph& graph, PipelineCache& cache,
                                                const UpscaleInputs& inputs, const Frame& frame,
                                                GraphTexture output) const noexcept;
    Result<void> StoreHistory(RenderGraph& graph, Context& context, const Frame& frame) noexcept;
    Context* FindContext(RenderSceneId scene, ViewId view) noexcept;
    void Retire(RenderHandle& handle) noexcept;
    void RemoveContextAt(usize index) noexcept;

    Allocator* allocator_ = nullptr;
    Array<Context> contexts_;
    Array<RenderHandle> pendingRetire_;
    Shaders shaders_;
    uint32 maxTextureSize_ = 0;
    bool engineShadersPresent_ = true;
    bool retireFailureLogged_ = false;
    bool missingShadersLogged_ = false;
};

} // namespace rocks::render
