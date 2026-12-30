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

// 장면 VT(런타임 가상 텍스처를 쓰고 읽기 — Docs/Design/VirtualTexture 7.9절)다. TestContent의
// /Game/VirtualTexture 머티리얼로 가상 텍스처 열다섯을 채우고 판 스물에서 읽어, 화면을 CPU 식과
// 대조한다. Forward+와 Deferred를 따로 돌린다. 단계마다 필요한 페이지가 다 올 때까지 프레임을
// 돌린다(시간을 재지 않는다).
namespace sandbox {

inline constexpr rocks::render::RenderSceneId VirtualTextureSceneId{86, 1, 0};

// self-test에서 빌리는 값이다. 포인터는 모두 null이 아니고 RunVirtualTextureScene 동안 산다.
struct VirtualTextureSceneInput {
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

void RunVirtualTextureScene(const VirtualTextureSceneInput& input,
                            void (*check)(bool, const char*) noexcept) noexcept;

} // namespace sandbox
