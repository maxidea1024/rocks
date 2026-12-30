#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/ShaderCode.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ResourceParameters/SamplerOverride.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/RenderGraph.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>
#include <TraceCapture/TraceCpuScope.h>

// 외부 temporal 업스케일러의 compute pass 하나와 그 텍스처 도우미다(Docs/Design/Renderer 50.7절
// UP3d 구현 메모). FSR CS 열(FsrUpscaler)과 FSR·DLSS가 같이 쓰는 입력 준비
// pass(UpscalerInputPasses)가 엔진 셰이더 집합에서 CS를 열고 파라미터 구조체로 pass를 넣는 같은
// 경로다.
//
// 사용 예(엔진 집합이 바뀔 때 열고, 프레임마다 넣는다):
//   UpscalerComputePassInfo info;
//   info.type = &FsrRcasComputeType;
//   info.layout = &shader::ShaderParameterLayoutOf<FsrRcasParameters>();
//   info.rootBytes = sizeof(FsrRcasConstants);
//   info.name = &RcasPassName;
//   info.what = "FSR RCAS";
//   info.bindings.writableTextures[0] = "fsrUpscaledOutputTarget";
//   UpscalerComputePass rcas;
//   if (!rcas.Open(allocator, set, info, &shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
//                  missingLogged)) { ... }
//   (void)rcas.Add(graph, cache, constants, rootBytes, parameters, groups);
namespace rocks::render {

// 루트 상수 구조체 byte의 최대다(가장 큰 것은 motion 준비 96 byte).
inline constexpr uint32 UpscalerMaxRootBytes = 128;

// compute pass 하나의 고정 정보다(정적 수명 값만 가리킨다).
struct UpscalerComputePassInfo {
    // 엔진 CS 타입과 퍼뮤테이션이다.
    const shader::ShaderTypeName* type = nullptr;
    uint32 permutation = 0;
    // 파라미터 구조체 layout이다(그래프 접근 수집·자원 지도).
    const shader::ShaderParameterLayout* layout = nullptr;
    // 루트 상수 구조체 byte(없으면 0, 최대 UpscalerMaxRootBytes)다.
    uint32 rootBytes = 0;
    TraceScopeName* name = nullptr;
    // 로그 이름이다(예: "FSR accumulate").
    const char* what = "";
    // 쓰기 텍스처 이름(slot 순서 — 파이프라인 state.bindings)이다.
    graphics::PipelineBindingNames bindings;
};

// 엔진 집합에서 연 compute pass 하나다(CS 항목·자원 지도·공통 cbuffer 지도·루트 상수 크기). 객체는
// 렌더러 스레드 하나에서 쓰고, 연 집합보다 먼저 Reset한다(집합 epoch가 바뀌면 다시 연다).
class ROCKS_RENDERER_API UpscalerComputePass final {
public:
    // info의 CS를 연다. constants는 공통 cbuffer 구조체 layout이고 CS가 그것을 선언했으면(쓰지
    // 않는 cbuffer는 컴파일러가 지운다) 상수 지도를 만든다(null이면 공통 cbuffer 없음).
    // missingLogged는 호출자의 "항목 없음 로그를 냈다" 표지다(같은 원인의 Error를 한 번만 낸다).
    // 실패: 집합에 항목 없음(쿠킹 누락 — FindEntry 오류와 Error 한 번), layout 없음·루트 상수가
    // info.rootBytes(또는 UpscalerMaxRootBytes)보다 큼 InvalidArgument, 지도 실패는 그 오류(모두
    // Log Error). 실패하면 닫힌 상태다.
    Result<void> Open(Allocator& allocator, ShaderSet& set, const UpscalerComputePassInfo& info,
                      const shader::ShaderParameterLayout* constants, bool& missingLogged) noexcept;

    // 닫는다(자원 지도를 놓는다).
    void Reset() noexcept;

    bool IsOpen() const noexcept {
        return resourceMap_ != nullptr;
    }

    // pass를 넣는다. constants는 공통 cbuffer(지도가 없으면 무시), root는 루트 상수 byte(연
    // CS가 루트 상수를 쓰면 info.rootBytes와 같은 크기, 아니면 무시), parameters는 그래프 arena의
    // 파라미터 구조체(info.layout)다. 기록 때 묶기에 실패하면 dispatch하지 않고 그래프마다 Error
    // 한 번이다(틀린 값을 조용히 쓰지 않는다). 실패: 닫힘·root 크기 틀림 InvalidArgument,
    // 파이프라인· 접근 수집·그래프 실패는 그 오류다.
    Result<void> Add(RenderGraph& graph, PipelineCache& cache, GraphConstantBuffer constants,
                     Span<const uint8> root, const void* parameters,
                     ComputeGroupCount groups) const noexcept;

private:
    UpscalerComputePassInfo info_;
    ShaderSet* set_ = nullptr;
    uint32 entry_ = 0;
    uint32 rootConstantBytes_ = 0;
    bool hasConstants_ = false;
    ShaderBindingMap constantMap_;
    UniquePtr<ShaderResourceMap> resourceMap_;
};

// 업스케일러 셰이더의 bilinear clamp 표본이다(FFX s_LinearClamp 자리).
ROCKS_RENDERER_API graphics::SamplerDesc UpscalerLinearClampSampler() noexcept;

// 파라미터 구조체 읽기 멤버에 texture와 bilinear clamp 표본을 넣는다.
template <typename Descriptor>
void UpscalerRead(GraphTextureParameter<Descriptor>& out, GraphTexture texture) noexcept {
    out.texture = texture;
    out.sampler = SamplerOverride::Of(UpscalerLinearClampSampler());
}

// CS가 쓰는 그래프 텍스처다(Storage, bilinear clamp 표본).
ROCKS_RENDERER_API Result<GraphTexture>
CreateUpscalerTexture(RenderGraph& graph, uint32 width, uint32 height, graphics::PixelFormat format,
                      const char* name, uint32 mipLevels = 1) noexcept;

// CPU 값으로 채운 높이 1·1 mip 샘플 텍스처다(LUT·기본 노출). pixels는 width 픽셀의 byte다.
ROCKS_RENDERER_API Result<GraphTexture>
CreateUpscalerConstantTexture(RenderGraph& graph, uint32 width, graphics::PixelFormat format,
                              Span<const uint8> pixels, const char* name) noexcept;

// texture mip 하나의 쓰기(ReadWrite) view다.
ROCKS_RENDERER_API Result<GraphTextureView>
UpscalerWriteView(RenderGraph& graph, GraphTexture texture, uint32 mip = 0) noexcept;

// 한 지우기 pass가 지우는 view의 최대 수다(FSR의 새 context — 오래 사는 아홉, 매 프레임 넷, spd mip
// 사슬 최대 열둘).
inline constexpr uint32 UpscalerMaxClears = 32;

// 지우기 하나다(텍스처 mip 하나의 쓰기 view 전체).
struct UpscalerClear {
    GraphTextureView view;
    ClearValue value;
    WritableTextureRegion region;
};

// 한 pass로 모은 지우기 목록이다. 그래프 arena에 만들고(pass가 기록될 때 읽는다) AddUpscalerClear로
// 채운 뒤 AddUpscalerClearPass 하나로 넣는다.
//
// 사용 예:
//   auto clears = graph.Arena().TryNew<UpscalerClearList>();
//   if (!clears || !AddUpscalerClear(graph, *clears.Value(), counter, 1, 1, ClearValue{}) ||
//       !AddUpscalerClearPass(graph, cache, set, ClearPassName, "FSR", clears.Value())) { ... }
struct UpscalerClearList {
    UpscalerClear clears[UpscalerMaxClears];
    uint32 count = 0;
    // 기록이 실패한 수다(그래프마다 Error 한 번만 낸다).
    uint32 failures = 0;
};

// texture mip 하나(width × height는 mip 0의 크기)를 value로 지우는 항목을 더한다. 실패: 목록이 가득
// 참 InvalidArgument, view 만들기 실패는 그 오류다.
ROCKS_RENDERER_API Result<void> AddUpscalerClear(RenderGraph& graph, UpscalerClearList& list,
                                                 GraphTexture texture, uint32 width, uint32 height,
                                                 const ClearValue& value, uint32 mip = 0) noexcept;

// list의 지우기를 compute pass 하나로 넣는다(빈 목록이면 넣지 않는다). name·what은 정적 수명이고
// what은 로그 이름이다(예: "FSR"). 기록 때 실패하면 그래프마다 Error 한 번이다.
ROCKS_RENDERER_API Result<void> AddUpscalerClearPass(RenderGraph& graph, PipelineCache& cache,
                                                     ShaderSet& shaders, TraceScopeName& name,
                                                     const char* what,
                                                     UpscalerClearList* list) noexcept;

} // namespace rocks::render
