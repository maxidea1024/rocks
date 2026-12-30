#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>

namespace sandbox {

// 반투명 조명 볼륨 self-test(Docs/Design/Renderer 52.5절 TLV1·52.6절 TLV2, Sandbox
// --renderer-self-test)다. 렌더러 없이 그래프에 볼륨 pass를 넣고 표본 대조
// CS(TranslucencyLightingVolumeProbeCompute) 결과를 readback해 CPU 참조
// (Renderer/TranslucencyLightingVolume.h)와 대조한다.
// - 알려진 값 볼륨(Sampled 4³ 넷 — cascade마다 다른 선형 값): UV·lerp = CPU, 표본 = CPU trilinear
//   (clamp), NonDirectional·Directional = GPU 표본 값의 CPU SH 식.
// - 같은 볼륨에 공간 blur(52.9절 TLV4a)를 건 볼륨: 표본 = CPU 필터 참조 texel의 CPU trilinear.
// - clear pass 뒤 볼륨(Dim 8·5 — group 4의 배수·아님)과 검정 1³: 표본·조명 모두 0.
// - 광원 주입(TLV2 — Dim 8, directional·point 둘·spot·rect·볼륨 밖 광원): lerp가 정확히 1인 inner
//   voxel 중심과 0인 outer voxel 중심의 ambient·directional = CPU 주입 참조, batch 켬·끔(정확한
//   rect), rect를 spot으로 읽는 갈래.
// 렌더러 안 볼륨(Deferred view만·상수 slot 값·주입 값)은 MaterialSceneSelfTest 장면 IM이 본다. 활성
// 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunTranslucencyLightingVolumeChecks(const char* name, rocks::graphics::Device& device,
                                                  rocks::Allocator& allocator) noexcept;

// 표본 하나: translated 위치, voxel offset, 법선과 방향 세기다(입력 48 byte와 같은 배치).
struct TranslucencyVolumeProbePoint {
    float position[3];
    float offset[3];
    float normal[3];
    float intensity;
};

// 결과의 표본당 float 수(float4 여섯 — (inner UV, lerp), (outer UV, 0), ambient, (directional, 0),
// NonDirectional, Directional)다.
inline constexpr rocks::uint32 TranslucencyVolumeProbeResultFloats =
    rocks::render::TranslucencyVolumeProbeResultBytes / sizeof(float);

// 표본 대조 CS(probes)를 그래프에 넣고 결과 버퍼를 export한다. 오류는 표본 없음 InvalidArgument,
// 그래프·pass 오류다.
rocks::Result<rocks::render::RenderHandle>
AddTranslucencyVolumeProbeExport(rocks::render::RenderGraph& graph,
                                 rocks::render::PipelineCache& cache, rocks::render::ShaderSet& set,
                                 const rocks::render::TranslucencyLightingVolumeShaders& opened,
                                 const rocks::render::TranslucencyLightingVolumeTextures& textures,
                                 const rocks::render::TranslucencyLightingVolumeConstants& space,
                                 rocks::Span<const TranslucencyVolumeProbePoint> probes) noexcept;

// export한 결과를 읽는다(GPU가 끝난 뒤 — results 크기만큼). 실패면 거짓이다.
bool ReadTranslucencyVolumeProbeResults(rocks::graphics::Device& device,
                                        rocks::render::RenderHandleTable& handles,
                                        rocks::render::RenderHandle exported,
                                        rocks::Span<float> results) noexcept;

// voxel 중심 표본 하나의 cascade·좌표다.
struct TranslucencyVolumeVoxelProbe {
    rocks::uint32 cascade = 0;
    rocks::IntVec3 coord;
};

// stride 간격 voxel 중심 가운데 CPU lerp가 정확히 1인 inner voxel과 0인 outer voxel을 표본으로
// 만든다(표본은 그 cascade texel 중심 값만 읽는다). out 둘을 비우고 채운다. 오류: 할당 실패.
rocks::Result<void>
MakeTranslucencyVolumeVoxelProbes(const rocks::render::TranslucencyLightingVolumeConstants& space,
                                  rocks::int32 dim, rocks::int32 stride,
                                  rocks::Array<TranslucencyVolumeProbePoint>& probes,
                                  rocks::Array<TranslucencyVolumeVoxelProbe>& voxels) noexcept;

// 결과의 ambient·directional이 clear 볼륨에 injection을 더한 CPU 참조(TranslucencyLightingVolume
// InjectVoxel의 합 — 허용 오차는 dispatch 기여 절대값 합의 상대값)와 같지 않은 표본 수다. 처음 몇
// 개는 label과 함께 찍는다. upperBound면 ambient 넷 칸이 CPU 값 + 여유 이하인가만 본다(그림자
// 광원을 atlas 없이 대조 — 그림자·단 masking은 줄이기만 한다, 52.7절).
//
// 주입 뒤 처리(52.9절 TLV4)는 post로 준다: ambientAdd는 모든 voxel ambient rgb에 더한 값(ambient
// cubemap 평균 색 합 — TLV4b), filterDim > 0이면 공간 blur 뒤 값(UE 여덟 trilinear 표본 = 축마다
// [¼, ½, ¼] clamp 커널 — TLV4a, Dim)이다. marks가 있으면 표지 소비 결과다(52.11절 TLV5b3 — cascade
// 순서로 Dim³씩, markDim): 표지 0 voxel에는 batch dispatch가 더하지 않고, blur가 있으면 표지 0
// voxel의 결과는 0이다.
struct TranslucencyVolumeInjectPost {
    rocks::Vec3d ambientAdd;
    rocks::int32 filterDim = 0;
    rocks::Span<const rocks::uint32> marks;
    rocks::int32 markDim = 0;
};

rocks::uint32 CountTranslucencyVolumeInjectMismatches(
    rocks::Span<const float> results, rocks::Span<const TranslucencyVolumeVoxelProbe> voxels,
    rocks::Span<const rocks::shader::ShaderFloat4> lightData,
    const rocks::render::TranslucencyLightingVolumeInjection& injection,
    const rocks::render::TranslucencyLightingVolumeConstants& space,
    const rocks::render::TranslucencyVolumeInjectOptions& options, bool upperBound,
    const char* label, const TranslucencyVolumeInjectPost& post = {}) noexcept;

} // namespace sandbox
