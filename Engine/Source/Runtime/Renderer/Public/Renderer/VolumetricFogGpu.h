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
#include <Renderer/DeferredLightingGpu.h>

// 볼륨 안개 pass 셋이다(Docs/Design/Renderer 40.5b절 VF2 — UE ComputeVolumetricFog: MaterialSetup →
// LightScattering → FinalIntegration). 결과는 적분 볼륨(3D RGBA16Float — (pre-exposed 내산란,
// 투과율))이고 안개 pass·투명 pass가 Fog 상수의 볼륨 칸으로 읽는다.
//
// 사용 예(렌더러 — view마다, 그림자 atlas·light grid 뒤):
//   VolumetricFogInputs inputs;
//   inputs.grid = view.volumetricFog.grid;
//   inputs.lighting = &lighting;          // 광원 자원(DeferredLightingInputs와 같은 칸)
//   inputs.bindings = fogBindings;        // View·Fog·SkyLight 상수
//   auto integrated = AddVolumetricFogPasses(graph, cache, shaders, volumetricFog_, inputs);
namespace rocks::render {

inline constexpr uint32 VolumetricFogPassCount = 3;

// 열린 CS 셋(MaterialSetup·LightScattering·FinalIntegration 순)이다.
struct VolumetricFogShaders {
    uint32 entries[VolumetricFogPassCount] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[VolumetricFogPassCount];
    UniquePtr<ShaderResourceMap> resourceMaps[VolumetricFogPassCount];

    bool IsOpen() const noexcept {
        return resourceMaps[VolumetricFogPassCount - 1] != nullptr;
    }
};

struct VolumetricFogInputs {
    // froxel 격자다(x·y·z > 0).
    IntVec3 grid;
    // 광원 자원(light data·grid·그림자 atlas·sky)이다. 색·깊이·GBuffer 칸은 읽지 않는다.
    const DeferredLightingInputs* lighting = nullptr;
    // View·Fog·SkyLight 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
};

// 엔진 집합에서 CS 셋을 연다. 실패: 셋 중 하나가 없음 NotFound(옛 쿠킹 — 호출자가 Error 한 번),
// 상수·자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenVolumetricFog(Allocator& allocator, ShaderSet& shaders,
                                                  const SharedConstantSlotTable& slots,
                                                  VolumetricFogShaders& out) noexcept;

// pass 셋을 넣고 적분 볼륨을 돌려준다. 오류: 열리지 않음·입력 없음 InvalidArgument,
// 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddVolumetricFogPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const VolumetricFogShaders& opened,
                       const VolumetricFogInputs& inputs) noexcept;

} // namespace rocks::render
