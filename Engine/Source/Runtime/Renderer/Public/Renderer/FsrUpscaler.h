#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderResourceMap.h>
#include <Renderer/FsrUpscalerMath.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/UpscalerComputePass.h>
#include <Renderer/UpscalerInputPasses.h>

// AMD FidelityFX Super Resolution 3.1 업스케일러 어댑터다(Docs/Design/Renderer 50.6절 UP2c — UE FSR
// plugin의 ITemporalUpscaler 자리). FFX host(fsr3upscalerDispatch)를 Rocks 렌더 그래프로 다시 쓴
// 것이고 셰이더는 엔진 CS 열 Fsr*Compute(UP2b)다. 장면 색(HDR, render 사각형)·깊이·velocity·노출을
// 받아 출력 크기 RGBA16Float 장면 색을 돌려준다(알파는 1).
//
// 사용 예(렌더러 Open 뒤 — UP2e):
//   auto fsr = UniquePtr<render::FsrUpscaler>::TryMake(allocator, allocator);
//   if (fsr) {
//       (void)gpu.SetTemporalUpscalerAdapter(device.Caps(), Move(fsr.Value()));
//   }
//
// 수명: history는 (장면, view)마다 하나다. 오래 사는 자원(accumulation·luma·luma history·internal
// upscaled 짝과 frame info)은 첫 프레임에 그래프가 만들어 export하고 다음 프레임부터 import한다.
// 놓은 handle은 TakeRetiredHandles로 넘긴다. 객체는 렌더러 스레드 하나에서 쓴다.
namespace rocks::render {

// 엔진이 소스로 싣는 FFX 업스케일러의 버전이다(50.1절). 반입을 갱신하면 함께 고친다.
inline constexpr UpscalerVersion FsrUpscalerVersion{3, 1, 6};

// FSR CS 열의 순서다(FFX 일곱·accumulate 두 판·RCAS). motion 준비·reactive 생성은 공용 입력
// pass(UpscalerInputPasses — 50.7절 UP3d)다.
enum class FsrPass : uint32 {
    PrepareInputs,
    LumaPyramid,
    ShadingChangePyramid,
    ShadingChange,
    PrepareReactivity,
    LumaInstability,
    Accumulate,
    AccumulateSharpen,
    Rcas
};

inline constexpr uint32 FsrPassCount = static_cast<uint32>(FsrPass::Rcas) + 1;

// 짝(ping-pong) 자원 수와 오래 사는 자원의 순서다.
inline constexpr uint32 FsrPairCount = 2;

enum class FsrPersistentTexture : uint32 {
    Accumulation0,
    Accumulation1,
    Luma0,
    Luma1,
    LumaHistory0,
    LumaHistory1,
    InternalUpscaled0,
    InternalUpscaled1,
    FrameInfo
};

inline constexpr uint32 FsrPersistentTextureCount =
    static_cast<uint32>(FsrPersistentTexture::FrameInfo) + 1;

class ROCKS_RENDERER_API FsrUpscaler final : public TemporalUpscalerAdapter {
public:
    // allocator는 context·자원 지도·반납 목록이 쓴다(어댑터보다 오래 산다). engineShaders는 장치
    // 형식의 Ready 엔진 셰이더 집합이고 생성 때만 읽는다: FSR 항목이 없으면(형식 거르기 —
    // D3D11_SM5·GLES, 50.6절 2) 지원 안 함이다. null이면 장치 능력만 본다(시험).
    explicit FsrUpscaler(Allocator& allocator, const ShaderSet* engineShaders = nullptr) noexcept;
    ~FsrUpscaler() override;

    FsrUpscaler(const FsrUpscaler&) = delete;
    FsrUpscaler& operator=(const FsrUpscaler&) = delete;

    TemporalUpscalerMethod Method() const noexcept override;

    // compute·확장 storage image 형식·typed UAV 확장 읽기·범위 view가 모두 있고 엔진 집합에 FSR
    // 항목이 있어야 지원이다(50.6절 UP2c — OpenGL ES·D3D11은 거짓).
    UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;

    // fraction [1/3, 1]의 render 크기다(FFX 품질 모드 범위 — 밖이면 InvalidArgument).
    Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept override;

    // FFX dispatch 순서대로 pass를 넣고 출력 크기 장면 색을 돌려준다. 반투명 앞 장면 색이 있고
    // 호출자 reactive가 없으면 reactive를 만든다(50.6절 UP2d). 실패: 입력 누락(색·깊이·
    // engineShaders)·크기 0·view 사각형이 장면 extent 밖·비율 범위 밖 InvalidArgument, 엔진 집합에
    // FSR 항목 없음 NotFound(쿠킹 누락), 파이프라인·그래프 실패는 그 오류다(모두 Log Error).
    Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                   const UpscaleInputs& inputs) noexcept override;

    void RetireView(ViewId view) noexcept override;
    void RetireSceneView(RenderSceneId scene, ViewId view) noexcept override;
    void ReleaseAll() noexcept override;
    void TakeRetiredHandles(Array<RenderHandle>& retired) noexcept override;

    // 살아 있는 context 수와 (장면, view) context의 최대 render·출력 크기다(시험·진단 — 없으면
    // false).
    usize ContextCount() const noexcept;
    bool ContextSizes(RenderSceneId scene, ViewId view, IntVec2& maxRenderSize,
                      IntVec2& upscaleSize) const noexcept;

private:
    // (장면, view) history다.
    struct Context {
        RenderSceneId scene;
        ViewId view;
        IntVec2 maxRenderSize;
        IntVec2 upscaleSize;
        RenderHandle persistent[FsrPersistentTextureCount];
        // export까지 마쳤는가(첫 프레임 뒤 참 — 거짓이면 그래프가 새로 만든다)다.
        bool created = false;
        // 이번 프레임 쓰기 짝 번호다(FFX isOddFrame).
        uint32 parity = 0;
        FsrConstantState constants;
    };

    // 엔진 집합 하나에서 연 CS 항목과 지도다.
    struct Shaders {
        ShaderSet* set = nullptr;
        uint64 epoch = 0;
        UpscalerComputePass passes[FsrPassCount];
    };

    Result<void> OpenShaders(ShaderSet& set) noexcept;
    Context* FindContext(RenderSceneId scene, ViewId view) noexcept;
    void RetireContextHandles(Context& context) noexcept;
    void RemoveContextAt(usize index) noexcept;

    Allocator* allocator_ = nullptr;
    Array<Context> contexts_;
    Array<RenderHandle> pendingRetire_;
    Shaders shaders_;
    UpscalerInputPasses inputPasses_;
    bool engineShadersPresent_ = true;
    bool retireFailureLogged_ = false;
    bool missingShadersLogged_ = false;
};

} // namespace rocks::render
