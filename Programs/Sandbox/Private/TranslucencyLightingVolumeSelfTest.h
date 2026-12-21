#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>

namespace sandbox {

// 반투명 조명 볼륨 self-test(Docs/Design/Renderer 52.5절 TLV1, Sandbox --renderer-self-test)다.
// 렌더러 없이 그래프에 볼륨 pass를 넣고 표본 대조 CS(TranslucencyLightingVolumeProbeCompute) 결과를
// readback해 CPU 참조(Renderer/TranslucencyLightingVolume.h)와 대조한다.
// - 알려진 값 볼륨(Sampled 4³ 넷 — cascade마다 다른 선형 값): UV·lerp = CPU, 표본 = CPU trilinear
//   (clamp), NonDirectional·Directional = GPU 표본 값의 CPU SH 식.
// - clear pass 뒤 볼륨(Dim 8·5 — group 4의 배수·아님)과 검정 1³: 표본·조명 모두 0.
// 렌더러 안 볼륨(Deferred view만·상수 slot 값)은 MaterialSceneSelfTest 장면 IM이 본다. 활성 엔진
// 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunTranslucencyLightingVolumeChecks(const char* name, rocks::graphics::Device& device,
                                                  rocks::Allocator& allocator) noexcept;

// 표본 대조 CS(이 시험의 고정 표본 여섯)를 그래프에 넣고 결과 버퍼를 export한다(장면 시험이 렌더러
// 볼륨에 쓴다). 오류는 그래프·pass 오류다.
rocks::Result<rocks::render::RenderHandle> AddTranslucencyVolumeProbeExport(
    rocks::render::RenderGraph& graph, rocks::render::PipelineCache& cache,
    rocks::render::ShaderSet& set, const rocks::render::TranslucencyLightingVolumeShaders& opened,
    const rocks::render::TranslucencyLightingVolumeTextures& textures,
    const rocks::render::TranslucencyLightingVolumeConstants& space) noexcept;

// export한 결과의 표본·조명 칸이 모두 0인가다(읽기 실패면 거짓 — GPU가 끝난 뒤 부른다).
bool TranslucencyVolumeProbeIsZero(rocks::graphics::Device& device,
                                   rocks::render::RenderHandleTable& handles,
                                   rocks::render::RenderHandle exported) noexcept;

} // namespace sandbox
