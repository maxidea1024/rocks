#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RendererGpu.h>

namespace rocks {
class AssetManager;
struct CookedManifest;
} // namespace rocks

namespace rocks::render {
class ShaderSet;
class SharedConstantSlotTable;
} // namespace rocks::render

// 장면 SP(광선이 맞은 표면의 물리 재질 — Docs/Design/MaterialSystem 21.11절 8번)다. TestContent의
// /Game/SurfaceTrace 머티리얼을 입힌 물체에 답을 CPU로 아는 광선을 쏘고, 맞은 그리기와 물리 재질
// 출력의 번호를 대조한다. 물체는 1000 cm 칸마다 한 벌이고 가운데가 칸의 가운데다.
//
// 프레임: (0) view 없이 물체를 더하고 모든 광선을 보낸다. 아직 없는 텍스처를 읽는 표면은
// NotReady다, (1) 텍스처를 잇고 view 둘과 함께 다시 보낸다, (2) view 없이 또 보낸다. 나머지 답은 늘
// 같다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId SurfaceTraceSceneId{89, 1, 0};

// self-test에서 빌리는 값이다. 포인터는 모두 null이 아니고 RunSurfaceTraceScene 동안 산다.
struct SurfaceTraceSceneInput {
    rocks::graphics::Device* device = nullptr;
    rocks::Allocator* allocator = nullptr;
    // Inline 렌더 lane이다(모든 handle이 이 lane 테이블에 있다).
    rocks::render::RenderLane* lane = nullptr;
    rocks::render::ShaderSet* engineShaders = nullptr;
    rocks::render::ShaderSet* projectShaders = nullptr;
    const rocks::render::SharedConstantSlotTable* slots = nullptr;
    rocks::render::RendererGpuDesc gpuDesc;
    // 쿠킹한 머티리얼을 경로로 찾아 읽는 곳이다.
    rocks::AssetManager* assets = nullptr;
    const rocks::CookedManifest* manifest = nullptr;
    // 물리 재질 출력이 없는 머티리얼(엔진 기본)이다. id는 장면이 다시 정한다.
    rocks::render::RenderMaterialDesc defaultMaterial;
    // retire한 handle이다(부르는 쪽이 장치가 끝난 뒤 테이블에서 뺀다).
    rocks::Array<rocks::render::RenderHandle>* removals = nullptr;
};

void RunSurfaceTraceScene(const SurfaceTraceSceneInput& input,
                          void (*check)(bool, const char*) noexcept) noexcept;

} // namespace sandbox
