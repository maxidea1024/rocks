#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RendererGpu.h>

namespace rocks::render {
class ShaderSet;
class SharedConstantSlotTable;
} // namespace rocks::render

// 장면 TG(지형 grass map — Docs/Design/Renderer 55.7절 TNR10)다. 장면 TR의 지형을 view 없이 그려
// 머티리얼 M_TerrainGrass의 weight, 물리 머티리얼 번호와 높이를 readback하고 정점마다 CPU 식과
// 대조한다.
//
// 프레임: (1) heightmap이 아직 없다 — NotReady, (2) 모두 준비됐다 — 결과, 엔진 기본 머티리얼의
// component는 Unsupported(그릴 것이 없다), 없는 component는 NotFound, (3) view가 있는 프레임에서도
// 같은 결과.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId TerrainGrassSceneId{78, 1, 0};

// self-test에서 빌리는 값이다. 포인터는 모두 null이 아니고 RunTerrainGrassScene 동안 산다.
struct TerrainGrassSceneInput {
    // 장치 이름이다(글에 쓴다).
    const char* name = "";
    rocks::graphics::Device* device = nullptr;
    rocks::Allocator* allocator = nullptr;
    // Inline 렌더 lane이다(모든 handle이 이 lane 테이블에 있다).
    rocks::render::RenderLane* lane = nullptr;
    rocks::render::ShaderSet* engineShaders = nullptr;
    rocks::render::ShaderSet* projectShaders = nullptr;
    const rocks::render::SharedConstantSlotTable* slots = nullptr;
    rocks::render::RendererGpuDesc gpuDesc;
    // 엔진 기본 머티리얼과 M_TerrainGrass의 추가다.
    rocks::render::RenderMaterialAdd defaultMaterial;
    rocks::render::RenderMaterialAdd grassMaterial;
    // retire한 handle이다(부르는 쪽이 장치가 끝난 뒤 테이블에서 뺀다).
    rocks::Array<rocks::render::RenderHandle>* removals = nullptr;
};

void RunTerrainGrassScene(const TerrainGrassSceneInput& input,
                          void (*check)(bool, const char*) noexcept) noexcept;

} // namespace sandbox
