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

// 볼륨 안개 pass 넷이다(Docs/Design/Renderer 40.5b·40.5c절 VF2·VF3 — UE ComputeVolumetricFog:
// ConservativeDepth → MaterialSetup → LightScattering → FinalIntegration). 결과는 적분 볼륨(3D
// RGBA16Float — (pre-exposed 내산란, 투과율))이고 안개 pass·투명 pass가 Fog 상수의 볼륨 칸으로
// 읽는다. 산란 볼륨과 보수 깊이는 다음 프레임 history로 쓰도록 출력에 함께 준다.
//
// 사용 예(렌더러 — view마다, 그림자 atlas·light grid 뒤):
//   VolumetricFogInputs inputs;
//   inputs.grid = view.volumetricFog.grid;
//   inputs.lighting = &lighting;          // 광원 자원(DeferredLightingInputs와 같은 칸)
//   inputs.bindings = fogBindings;        // View·Fog·SkyLight 상수
//   inputs.sceneDepth = output.depth;     // 단일 표본 장면 깊이
//   auto outputs = AddVolumetricFogPasses(graph, cache, shaders, volumetricFog_, inputs);
namespace rocks::render {

inline constexpr uint32 VolumetricFogPassCount = 4;

// 열린 CS 넷(ConservativeDepth·MaterialSetup·LightScattering·FinalIntegration 순)이다.
struct VolumetricFogShaders {
    uint32 entries[VolumetricFogPassCount] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                                              NoShaderSetEntry};
    SharedConstantSlotMap slotMaps[VolumetricFogPassCount];
    UniquePtr<ShaderResourceMap> resourceMaps[VolumetricFogPassCount];

    bool IsOpen() const noexcept {
        return resourceMaps[VolumetricFogPassCount - 1] != nullptr;
    }
};

// 볼륨 머티리얼 voxel화 atlas 둘이다(40.5i절 VF5 — (산란, 소멸)·발광, 없으면 null).
struct VolumetricFogVoxelTargets {
    GraphTexture scattering;
    GraphTexture emissive;
};

struct VolumetricFogInputs {
    // froxel 격자다(x·y·z > 0).
    IntVec3 grid;
    // 광원 자원(light data·grid·그림자 atlas·sky)이다. 색·깊이·GBuffer 칸은 읽지 않는다.
    const DeferredLightingInputs* lighting = nullptr;
    // View·Fog·SkyLight 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 단일 표본 장면 깊이(보수 깊이·깊이 제약 — 40.5c절)다.
    GraphTexture sceneDepth;
    // 보수 깊이 pass를 넣는가(Fog 상수 표지와 같아야 한다)다.
    bool conservativeDepth = false;
    // 지난 프레임 산란 볼륨·보수 깊이(history — 없으면 null, 셰이더는 가중치 0·표지 끔이라 읽지
    // 않는다)다.
    GraphTexture lightScatteringHistory;
    GraphTexture prevConservativeDepth;
    // 먼 하늘빛 LUT(1×1 — 덮어쓰기 sky의 대기 ambient, 40.5b절 VF2r; 대기가 없으면 검은 LUT)다.
    // 없으면 InvalidArgument다.
    GraphTexture distantSkyLightLut;
    // 지역 안개 볼륨(40.5f절 LFV2 — PackLocalFogVolumeData를 올린 RGBA32Float view와 tile 목록
    // R32Uint view, 안개 pass와 같은 buffer)이다. 필수다(볼륨이 없으면 머리만 — 수 0).
    GraphBufferView localFogVolumeData;
    GraphBufferView localFogVolumeTiles;
    // 구름 그림자 표본 값(44.5d절 VC4b4 — PackCloudShadowSamplingBuffer를 올린 RGBA32Float view,
    // 맵은 lighting->cloudShadowMaps)이다. 필수다.
    GraphBufferView cloudShadowSampling;
    // 볼륨 머티리얼 voxel화 atlas(40.5i절 VF5 — 없으면 null, MaterialSetup이 1×1 검정을 읽고
    // 건너뛴다)다.
    VolumetricFogVoxelTargets voxels;
    // 볼륨 라이트맵(30.7.3절 RS7e5a — PackGpuSceneVolumeLightmapRow를 올린 RGBA32Float view와 3D
    // 텍스처 둘)이다. 필수다(볼륨이 없으면 0인 행과 빈 볼륨 — 셰이더가 행의 칸 수를 보고 읽지
    // 않는다).
    GraphBufferView volumeLightmapConstants;
    GraphTexture volumeLightmapStack;
    GraphTexture volumeLightmapAmbient;
};

// pass 결과다: 적분 볼륨, 이번 산란 볼륨(history로 export), 보수 깊이(켬일 때만 — 아니면 null).
struct VolumetricFogOutputs {
    GraphTexture integrated;
    GraphTexture lightScattering;
    GraphTexture conservativeDepth;
};

// 엔진 집합에서 CS 셋을 연다. 실패: 셋 중 하나가 없음 NotFound(옛 쿠킹 — 호출자가 Error 한 번),
// 상수·자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenVolumetricFog(Allocator& allocator, ShaderSet& shaders,
                                                  const SharedConstantSlotTable& slots,
                                                  VolumetricFogShaders& out) noexcept;

// pass를 넣고 결과를 돌려준다. history·보수 깊이가 없을 때 그 자리에는 이미 묶인 다른 텍스처를
// 둔다(셰이더가 표지로 읽지 않는다). 오류: 열리지 않음·입력 없음(장면 깊이 포함) InvalidArgument,
// 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<VolumetricFogOutputs>
AddVolumetricFogPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                       const VolumetricFogShaders& opened,
                       const VolumetricFogInputs& inputs) noexcept;

} // namespace rocks::render
