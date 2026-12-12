#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SubsurfaceTilesGpu.h>

// 화면 공간 산란 setup·분리형 합성곱 pass의 그래프 쪽이다(Docs/Design/Renderer 32.8.4절 RS9b3b — UE
// AddSubsurfaceViewPass의 강제 분리형 갈래). 엔진 셰이더 SubsurfaceSetupCompute(main·passthrough 두
// 번)와 SubsurfaceSeparableCompute(가로·세로)를 RS9b3a 타일 목록의 간접 dispatch로 넣는다. 텍스처
// 셋 (Setup·SubpassOne·SubpassTwo — 산란 extent, RGBA16Float)은 늘 0으로 지운 뒤 쓴다.
// RendererGpu가 타일 분류 바로 뒤에 넣고, 재합성(32.8.5절 RS9b3c)이 SubpassTwo를 읽는다. 읽는
// 쪽이 없으면 그래프가 pass를 지운다(side effect 아님 — 시험·진단은 export로 남긴다).
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 한 번):
//   render::SubsurfaceSeparableShaders shaders;
//   (void)render::OpenSubsurfaceSeparable(allocator, engineSet, slots, shaders);
//   auto scattered = render::AddSubsurfaceSeparablePasses(graph, cache, engineSet, shaders,
//   inputs);
namespace rocks::render {

// 열린 setup·분리형 CS와 Burley setup CS(32.9절 RS9b4 — 같은 원문)다.
struct SubsurfaceSeparableShaders {
    static constexpr uint32 Count = 3;
    uint32 entries[Count] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[Count];
    UniquePtr<ShaderResourceMap> resources[Count];
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct SubsurfaceSeparableInputs {
    // 조명 pass 뒤 장면 색(a = 확산 몫 휘도), 장면 깊이(reversed-Z), GBuffer B·D, profile atlas다.
    GraphTexture sceneColor;
    GraphTexture depth;
    GraphTexture gbufferB;
    GraphTexture gbufferD;
    GraphTexture subsurfaceProfileAtlas;
    // RS9b3a 타일 분류 결과(viewport·타일 차원·목록·간접 인자)다.
    SubsurfaceTileOutputs tiles;
    // 장면 extent와 view 사각형(픽셀)이다.
    IntVec2 sceneExtent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // HalfRes인가, 표본 집합(SubsurfaceKernelForSampleSet), 입력 bilinear 필터, SSSScaleX·Z다.
    bool halfRes = true;
    uint32 sampleSet = 2;
    bool bilinearFilter = true;
    double sssScaleX = 0.0;
    double sssScaleZ = 0.0;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 렌더러의 묶기 실패 수(원자로 더함 — 그래프 실행 동안 살아 있어야 한다)다.
    uint32* bindFailures = nullptr;
};

// 결과 텍스처 셋이다(산란 extent, RGBA16Float): Setup(확산 몫·알파 깊이), SubpassOne(가로 결과·알파
// 깊이), SubpassTwo(세로 결과 또는 passthrough setup·알파 mask)다.
struct SubsurfaceSeparableOutputs {
    GraphTexture setup;
    GraphTexture subpassOne;
    GraphTexture subpassTwo;
    // Burley 갈래(32.9절 RS9b4)만: 타일 종류 OR(R32Uint, 타일 수 칸 — Burley setup main이
    // 쓴다)이다.
    GraphBuffer tileTypeFlags;
};

// Burley 갈래 setup의 추가 입력이다(32.9.4절): Setup mip 수(1이면 강제 분리형과 같은 한 장),
// profile id cache(산란 extent R32Uint — Burley 쪽이 먼저 지운다)와 그것을 쓰는가다.
struct SubsurfaceBurleySetupInputs {
    uint32 setupMipCount = 1;
    GraphTexture profileIds;
    bool profileIdCache = false;
};

// clear·setup 둘만 넣는다(분리형 합성곱 없음). burley가 null이면 강제 분리형 setup(RS9b3b), 아니면
// Burley setup(종류 분류·cache — Setup은 mip 수만큼, mip 0만 지운다)이다. 실패는
// AddSubsurfaceSeparablePasses와 같다.
ROCKS_RENDERER_API Result<SubsurfaceSeparableOutputs>
AddSubsurfaceSetupPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const SubsurfaceSeparableShaders& opened,
                         const SubsurfaceSeparableInputs& inputs,
                         const SubsurfaceBurleySetupInputs* burley) noexcept;

// 분리형 가로·세로만 넣는다. 강제 분리형(skipBurley 거짓)은 AllNonPassthrough 목록, Burley 갈래는
// SEPARABLE 목록이고 중심 profile이 Burley인 픽셀은 쓰지 않는다(UE MainIndirectDispatchCS).
ROCKS_RENDERER_API Result<void> AddSubsurfaceSeparableBlurPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SubsurfaceSeparableShaders& opened, const SubsurfaceSeparableInputs& inputs,
    const SubsurfaceSeparableOutputs& outputs, bool skipBurley) noexcept;

// 엔진 집합에서 setup·분리형 CS를 연다. 실패: 집합에 SubsurfaceSetupCompute가 없음(Deferred를
// 쿠킹하지 않음) NotFound — 로그 없음, 그 밖(분리형 CS 없음·지도 실패)은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSubsurfaceSeparable(Allocator& allocator, ShaderSet& shaders,
                                                        const SharedConstantSlotTable& slots,
                                                        SubsurfaceSeparableShaders& out) noexcept;

// view 하나의 clear·setup 둘·분리형 둘 pass를 넣는다. 실패: 셰이더가 열리지 않음·입력 없음
// InvalidArgument, 그래프 자원·파이프라인 오류.
ROCKS_RENDERER_API Result<SubsurfaceSeparableOutputs>
AddSubsurfaceSeparablePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const SubsurfaceSeparableShaders& opened,
                             const SubsurfaceSeparableInputs& inputs) noexcept;

} // namespace rocks::render
