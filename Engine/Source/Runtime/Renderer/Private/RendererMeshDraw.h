// 메시 pass 그리기 하나의 기록 값과 그 pass 상태 도구다(Renderer 내부 — RendererGpu.cpp에서 옮겼다:
// 메시 그리기와 지형 그리기(RendererTerrainGpu.cpp)가 같이 쓴다,
// Docs/Design/Renderer 24.5절·45.2.10절).
#pragma once

#include "RendererMaterialDraw.h"

#include <Base/Types.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/TerrainBindingSlots.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

// 메시 묶음의 listEntry 값이다(묶음 시작이 instanceOffset과 같다).
inline constexpr uint32 NoDrawListEntry = 0xFFFF'FFFFu;

// pass 실행 때 그리기 하나다. 메시 값은 그래프 arena에 복사한다(실행은 기록 뒤 — 메시 테이블이 그
// 사이 다른 장면 적용으로 바뀌어도 된다). 머티리얼 pass는 material이 있고 정점 stream이 여럿일 수
// 있다.
struct DrawBatch {
    graphics::PipelineHandle pipeline;
    GraphBuffer streams[graphics::MaxVertexStreams];
    uint64 streamOffsets[graphics::MaxVertexStreams] = {};
    uint32 streamCount = 0;
    GraphBuffer indexBuffer;
    uint64 indexOffset = 0;
    graphics::IndexFormat indexFormat = graphics::IndexFormat::UInt16;
    uint32 texCoordCount = 0;
    const RenderMeshSection* sections = nullptr;
    uint32 sectionCount = 0;
    uint32 instanceOffset = 0;
    uint32 instanceCount = 0;
    // 간접 인자가 읽는 InstanceIndices 항목이다. 있으면 그 항목 하나가 instanceCount개를 대신하고,
    // NoDrawListEntry면 항목이 instanceOffset부터 instanceCount개다. 지형은 instanceOffset이 LOD
    // 블록 시작이고 입자는 입자 색인 목록의 시작이라 따로 둔다(45.2.12절 TNR1d1, 27.10절).
    uint32 listEntry = NoDrawListEntry;
    const MaterialDraw* material = nullptr;
    // 그리기마다 다른 viewport·scissor·공유 상수 묶음(그림자 atlas 타일 — 26.6절)이다. null이면
    // pass 값이다.
    const graphics::Viewport* viewport = nullptr;
    const graphics::ScissorRect* scissor = nullptr;
    const SharedConstantBindings* bindings = nullptr;
    // 간접 그리기(27.7절 RS4b): 있으면 section마다 인자 버퍼의 (firstArg + section)번째
    // DrawIndexedIndirectArguments로 그린다(instanceCount는 GPU 간추리기 수).
    bool indirect = false;
    GraphBuffer indirectArgs;
    uint32 firstArg = 0;
    // 스텐실 기준 값이다(base pass — decal을 받으면 RendererStencilReceiveDecal, 30.5절 RS7d0.
    // custom depth pass — 물체의 스텐실 값, 51.9.5절 PP6b. 투명 pass — responsive AA 재질이면
    // RendererStencilResponsiveAA, 53.8절). 스텐실을 쓰지 않는 파이프라인은
    // 무시한다.
    uint32 stencilReference = 0;
    // base pass 묶음의 인스턴스가 contact shadow를 드리운다(34.2절 RS10e1 — 그리기 flag).
    bool castContactShadow = false;
    // base pass 묶음의 인스턴스가 자기 전용 물체별 그림자를 받는다(53.3절 — 그리기 flag).
    bool selfShadowOnly = false;
    // base pass·반투명 묶음의 인스턴스가 holdout이다(46.5절 HO2·46.7절 HO4 — 그리기 flag).
    bool alphaHoldout = false;
    // 반투명 holdout 누적 pass의 그리기다(46.7절 HO4 — 그리기 flag).
    bool translucentHoldoutPass = false;
    // 편집 hit proxy pass의 섹션 + 1이다(49.10절 SP-RN2d — 다른 pass와 지형은 0).
    uint32 hitProxySection = 0;
    // 같은 pass의 LOD + 1이다(InstanceBatch::hitProxyLod — 카메라가 LOD를 고르지 않은 행은 0).
    uint32 hitProxyLod = 0;
    // 정점 입력 레코드 위치다(MeshDrawConstants::vertexInputRecord — skinned는 skin 레코드 헤더
    // 원소 번호(38.5a절 RS12a), 지형은 지형 레코드 첫 원소(45.2.8), 정적은 0).
    uint32 vertexInputRecord = 0;
    // 입자 색인 목록이 없다(입자 번호 = 인스턴스 번호 — 그리기 flag).
    bool particleIdentity = false;
    // 화소 애니메이션 머티리얼의 velocity 그리기다(54.1절 5 — 그리기 flag).
    bool pixelAnimation = false;
    // velocity를 깊이로만 구하는 반투명 velocity 그리기다(54.6절 TS5a — 그리기 flag).
    bool velocityFromDepth = false;
    // 머티리얼 없는 그리기의 상수 자리·자원 지도다(38.5a절 RS12a — skinned 위치 전용 셰이더는
    // skin 자료 때문에 정적 셰이더와 자리가 다르다). 없으면 pass 값이다.
    const SharedConstantSlotMap* slotMap = nullptr;
    const ShaderResourceMap* resourceMap = nullptr;
    // 머티리얼 없는 그리기가 가상 그림자의 풀을 읽고 쓰는 지도다. 없으면 null이다.
    const ShaderResourceMap* passMap = nullptr;
    // 간접 인자 앞에 놓인 머리의 byte 수다. firstArg는 그 뒤의 인자부터 센다.
    uint64 indirectOffset = 0;
    // 가상 그림자 그리기의 자리(VirtualShadowMeshWindowSizes)다. 다른 pass는 0이다.
    uint32 virtualShadowSlot = 0;
    // 이 그리기를 만든 묶음의 번호다. 그리지 못한 묶음은 그리기가 없으므로 번호가 건너뛴다.
    uint32 source = 0;
    // 지형 그리기의 heightmap 묶기 자리와 그 그래프 텍스처다(45.2.10절 TNR1b3b2 — 지형이 아니면
    // null). 실행이 머티리얼 다음에 단계마다 묶고 그린 뒤 푼다(BindTerrainHeightmap).
    const TerrainBindingSlots* terrainSlots = nullptr;
    GraphTexture terrainHeightmap;
};

// draws의 섹션마다 간접 인자 template(IndirectArgsTemplateUints개)을 순서대로 채운다(27.7절). out은
// 섹션 수의 합 × IndirectArgsTemplateUints칸이다.
inline void FillIndirectArgsTemplates(Span<const DrawBatch> draws, Span<uint32> out) noexcept {
    usize at = 0;
    for (const DrawBatch& draw : draws) {
        const bool oneEntry = draw.listEntry != NoDrawListEntry;
        for (uint32 section = 0; section < draw.sectionCount; ++section) {
            out[at++] = draw.sections[section].indexCount;
            out[at++] = draw.sections[section].firstIndex;
            out[at++] = oneEntry ? draw.listEntry : draw.instanceOffset;
            out[at++] = oneEntry ? 1u : draw.instanceCount;
            out[at++] = oneEntry ? draw.instanceCount : 1u;
        }
    }
}

// 깊이 상태에 스텐실 bit 하나의 쓰기를 더한다(UE SetDepthStencilStateForBasePass — 스텐실
// Always·통과 Replace, 쓰기 mask는 그 bit만, 기준 값은 그리기마다, 30.5절 RS7d0·53.8절 FU8).
inline graphics::DepthStencilState WithStencilBit(graphics::DepthStencilState state,
                                                  uint8 bit) noexcept {
    state.stencilTest = true;
    state.stencilWriteMask = bit;
    graphics::StencilFace face;
    face.compare = graphics::CompareFunction::Always;
    face.pass = graphics::StencilOperation::Replace;
    state.front = face;
    state.back = face;
    return state;
}

// 그림자 depth 상태다(보통 Z — LessEqual, 쓰기, 26.6절).
inline graphics::DepthStencilState ShadowDepthState() noexcept {
    graphics::DepthStencilState state = DepthReadWrite();
    state.depthCompare = graphics::CompareFunction::LessEqual;
    return state;
}

inline graphics::RasterState RasterFor(graphics::CullMode cull) noexcept {
    graphics::RasterState raster;
    raster.cullMode = cull;
    return raster;
}

// 지형의 heightmap을 읽는 쪽이다.
enum class TerrainHeightmapUse : uint8 {
    // 정점 단계는 point, 픽셀 단계는 bilinear로 읽는다.
    Draw,
    // 정점만 읽는 CS다(point).
    VertexCompute,
    // 픽셀처럼 법선을 읽는 CS다(bilinear). 정점은 texel의 가운데를 읽으므로 값이 같다.
    SurfaceCompute
};

// 지형 그리기의 heightmap 텍스처·샘플러를 단계마다 묶는다(45.2.10절 TNR1b3b2 — UE
// LandscapeRender.cpp:2350–2352, 모두 clamp). CS는 자리 0이 compute 단계다. 샘플러 묶기가 실패하면
// 거짓이다(그 그리기는 건너뛴다).
bool BindTerrainHeightmap(GraphPassContext& pass, const TerrainBindingSlots& slots,
                          GraphTexture heightmap, TerrainHeightmapUse use) noexcept;

// 지형 그리기 뒤 heightmap 텍스처·샘플러 자리를 기록 시작 상태로 푼다(다음 머티리얼 그리기의 같은
// 자리 자기 샘플러가 지형 point·clamp를 쓰지 않게 — 45.2.10절).
ROCKS_RENDERER_API void UnbindTerrainHeightmap(graphics::CommandContext& commands,
                                               const TerrainBindingSlots& slots,
                                               bool compute) noexcept;

} // namespace rocks::render
