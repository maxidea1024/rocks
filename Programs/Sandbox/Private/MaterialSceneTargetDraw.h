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

// 장면 TD(render target에 머티리얼 그리기 — Docs/Design/RenderTargetTexture 7.6절 RT6c)다.
// TestContent의 /Game/TargetDraw 머티리얼을 packet으로 그리고, 대상의 픽셀을 CPU 식과 대조한다.
//
// 프레임: (0) view 없이 모든 대상을 지우고, 텍스처가 아직 없는 그리기와 그 뒤의 그리기는 NotReady,
// (1) 그 둘을 다시 보내고 나머지를 모두 그리며, view 둘이 같은 프레임에 그린 대상을 읽는다,
// (2) 다른 색으로 지운 대상을 view가 바로 읽는다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId TargetDrawSceneId{79, 1, 0};

// self-test에서 빌리는 값이다. 포인터는 모두 null이 아니고 RunTargetDrawScene 동안 산다.
struct TargetDrawSceneInput {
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
    // 쿠킹한 머티리얼을 경로로 찾아 읽는 곳이다.
    rocks::AssetManager* assets = nullptr;
    const rocks::CookedManifest* manifest = nullptr;
    // 엔진 기본 머티리얼이다(id는 장면이 다시 정한다).
    rocks::render::RenderMaterialDesc defaultMaterial;
    // 한 변이 100 cm이고 법선이 +Z인 plane이다.
    rocks::render::RenderMeshDesc plane;
    // retire한 handle이다(부르는 쪽이 장치가 끝난 뒤 테이블에서 뺀다).
    rocks::Array<rocks::render::RenderHandle>* removals = nullptr;
};

void RunTargetDrawScene(const TargetDrawSceneInput& input,
                        void (*check)(bool, const char*) noexcept) noexcept;

} // namespace sandbox
