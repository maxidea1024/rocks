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

// 장면 FT(글꼴 샘플 노드 — Docs/Design/MaterialSystem 6.15절 FS4)다. TestContent의 /Game/FontSample
// 머티리얼을 페이지와 크기가 같은 render target에 그린다. 픽셀 가운데가 texel 가운데이므로 대상의
// 값은 쿠킹한 페이지를 CPU로 푼 값과 같아야 한다.
//
// 색 페이지, 같은 글꼴의 둘째 페이지, 거리장 페이지, 파라미터의 기본값, 인스턴스가 바꾼 글꼴과
// 페이지를 본다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId FontSampleSceneId{92, 1, 0};

// self-test에서 빌리는 값이다. 포인터는 모두 null이 아니고 RunFontSampleScene 동안 산다.
struct FontSampleSceneInput {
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
    // 쿠킹한 글꼴 페이지와 머티리얼을 경로로 찾아 읽는 곳이다.
    rocks::AssetManager* assets = nullptr;
    const rocks::CookedManifest* manifest = nullptr;
    // 엔진 기본 머티리얼이다(id는 장면이 다시 정한다).
    rocks::render::RenderMaterialDesc defaultMaterial;
    // retire한 handle이다(부르는 쪽이 장치가 끝난 뒤 테이블에서 뺀다).
    rocks::Array<rocks::render::RenderHandle>* removals = nullptr;
};

void RunFontSampleScene(const FontSampleSceneInput& input,
                        void (*check)(bool, const char*) noexcept) noexcept;

} // namespace sandbox
