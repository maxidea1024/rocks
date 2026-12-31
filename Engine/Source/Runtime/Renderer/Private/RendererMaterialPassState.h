// 머티리얼 메시 pass의 파이프라인 상태다(Renderer 내부 — RendererGpu.cpp에서 옮겼다: 메시
// 그리기(recordMaterialDraws)와 지형 그리기(RendererTerrainGpu.cpp)가 같이 쓴다,
// Docs/Design/Renderer 24.5절·45.2.12절).
#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/TranslucencyComposition.h>

namespace rocks::render {

struct RenderMaterial;
struct RuntimeVirtualTexturePageTargets;

// pass 하나에서 머티리얼 그리기의 상태를 정하는 값이다.
struct MaterialPassStateDesc {
    MeshPass pass = MeshPass::BasePass;
    graphics::CullMode cull = graphics::CullMode::Back;
    // 삼각형 모서리만 그리는가다(Wireframe pass는 늘 그렇다). 장치에 wireframeFill이 있어야 한다.
    bool wireframe = false;
    // 그리는 머티리얼의 테이블 값이다(블렌드 모드·shading model·마스크). 테이블에서 빠졌으면
    // null이고 보통 투명·마스크 없음으로 본다.
    const RenderMaterial* material = nullptr;
    // 머티리얼 depth pass 셰이더가 있는가다(prepass가 마스크를 이미 적용했는지 판정한다).
    bool hasDepth = false;
    // Deferred view(GBuffer 타깃)인가, pass에 붙은 GBuffer D·E, 셰이더가 쓰는 D·E다.
    bool gbuffer = false;
    GBufferOptionalTargets attached;
    GBufferOptionalTargets written;
    // 다층 저장 Deferred view인가다(LayeredSurface 8.6절 — base pass가 다층 저장 대상에 쓴다).
    bool layered = false;
    // depth prepass가 깊이를 만들었는가다(base pass).
    bool prepass = false;
    // 깊이 대상 없이 그리는 투명 pass인가다.
    bool withoutDepth = false;
    TranslucentBlendPass translucentBlend = TranslucentBlendPass::Standard;
    // 투명 그리기가 responsive AA 스텐실을 쓰는가다(53.8절 FU8).
    bool responsiveStencil = false;
    // 굴절 누적 pass가 거친 굴절 대상 둘도 쓰는가다(53.10절 FU10).
    bool roughDistortion = false;
    // 쿠킹 형식에 dual source blending이 있는가다(얇은 투명 블렌드).
    bool dualSourceBlending = false;
    // custom depth pass의 스텐실 갈래다(51.9.5절 PP6b — 다른 pass는 읽지 않는다).
    CustomDepthStencil customDepthStencil;
    // 가상 텍스처 페이지의 target이다. 그 pass(RuntimeVirtualTexture)만 읽고, 그때는 material과
    // 함께 반드시 준다.
    const RuntimeVirtualTexturePageTargets* pageTargets = nullptr;
    // view 표본 수와 장면 깊이·velocity 형식이다.
    uint32 viewSamples = 1;
    graphics::PixelFormat sceneDepthFormat = graphics::PixelFormat::Unknown;
    graphics::PixelFormat sceneVelocityFormat = graphics::PixelFormat::Unknown;
};

// 편집 pass(49.4·49.5절 SP-RN2 — hit proxy 둘·선택 깊이)인가다.
bool IsEditorMeshPass(MeshPass pass) noexcept;

// 가상 그림자의 풀에 그리는 pass(Docs/Design/VirtualShadows 8.1절)인가다. 붙인 대상이 없고 표본은
// 하나다.
bool IsVirtualShadowPass(MeshPass pass) noexcept;

// 편집 pass의 색 형식이다(hit proxy id RendererHitProxyFormat, 선택 코드
// RendererEditorSelectionFormat).
graphics::PixelFormat EditorMeshPassColorFormat(MeshPass pass) noexcept;

// 편집 pass의 대상 상태를 쓴다: 색 하나(hit proxy는 섹션 색까지 둘 — 49.10절 SP-RN2d)와, 따로 지운
// 깊이에 시험·쓰기(1표본)다. pass는 IsEditorMeshPass여야 한다.
void SetEditorMeshPassTargets(graphics::PipelineDesc& state, MeshPass pass) noexcept;

// 색 대상·블렌드·깊이·스텐실·표본 수·래스터·그리기 상수·binding 이름을 request.state에 쓴다. 정점
// 배치와 셰이더는 부른 쪽이 쓴다.
//
// 사용 예:
//   GraphicsPipelineRequest request;           // 셰이더·정점 배치를 채운다
//   MaterialPassStateDesc desc;
//   desc.pass = MeshPass::Translucent;
//   desc.material = materials.Find(id);
//   SetMaterialPassState(request.state, desc);
//   auto pipeline = cache.FindOrCreate(request);
void SetMaterialPassState(graphics::PipelineDesc& state,
                          const MaterialPassStateDesc& desc) noexcept;

// View 상수 표본 수가 대상 표본 수와 같아야 하는 pass인가다(31.10절 RS8c1 — 그림자 depth와 가상
// 그림자는 clip만 쓰고 view 0 View 블록을 함께 쓴다, 재질 voxel화와 반투명 그림자 깊이는 view와
// 무관하다).
bool MaterialPassReadsViewSamples(MeshPass pass) noexcept;

} // namespace rocks::render
