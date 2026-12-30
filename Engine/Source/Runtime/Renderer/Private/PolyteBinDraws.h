#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>

#include "RendererMaterialDraw.h"

namespace rocks::render {

struct PolyteShadingOutput;
struct PolyteViewInputs;
struct PolyteViewOutput;

} // namespace rocks::render

// 셰이딩 bin마다 간접 그리기 하나를 내는 Polyte pass(base pass, 머티리얼 velocity, 머티리얼
// 래스터)가 함께 쓰는 도구다(Docs/Design/Polyte 5.7절, 6.1.2절, 6.2.3절).
namespace rocks::render::polyte_bins {

// bin 하나의 그리기다(그래프 arena).
struct Draw {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderResourceMap* polyteMap = nullptr;
    MeshDrawConstants constants;
    uint64 argumentOffset = 0;
    // cluster 목록 대신 나눈 작은 삼각형의 목록을 그린다(9.4절). 줄의 자리는 같다.
    bool displaced = false;
};

// 그리기가 읽는 cluster 목록의 줄을 정한다. 메인 view는 줄 번호가 bin 번호다.
void UseListRow(Draw& draw, uint32 row) noexcept;

// Parameters는 pass의 Polyte 자원 구조체다.
template <typename Parameters>
struct PassRecord {
    Span<const Draw> draws;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    const Parameters* polyte = nullptr;
    GraphBuffer arguments{};
    // displaced인 그리기의 것이다. null이면 그 그리기를 건너뛴다(이번 단계에 나눈 것이 없다).
    GraphBuffer displacedArguments{};
    // 다층 저장 base pass의 저장 이미지다(없으면 null).
    GraphTextureView layeredStorage{};
    graphics::Viewport viewport{};
    graphics::ScissorRect scissor{};
    StringView passName{};
};

// 묶지 못한 그리기는 건너뛰고 pass마다 한 번 알린다.
template <typename Parameters>
void Execute(GraphPassContext& pass, const PassRecord<Parameters>& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    bool reported = false;
    for (const Draw& draw : record.draws) {
        if (draw.displaced && record.displacedArguments.IsNull()) {
            continue;
        }

        commands.SetPipeline(draw.pipeline);
        const MaterialDraw& material = *draw.material;
        if (!record.bindings.Apply(commands, material.slotMap) ||
            !pass.SetParameters(*material.resourceMap, record.parameters) ||
            !pass.SetParameters(*draw.polyteMap, record.polyte) || !BindMaterial(pass, material)) {
            if (!reported) {
                Log::Error(LogRenderer,
                           "Polyte {Pass} could not bind its constants or scene resources; the "
                           "draw is skipped",
                           record.passName);
                reported = true;
            }

            continue;
        }

        if (!record.layeredStorage.IsNull()) {
            commands.SetWritableTexture(0, pass.View(record.layeredStorage));
        }

        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(draw.constants));
        commands.DrawIndirect(
            pass.Buffer(draw.displaced ? record.displacedArguments : record.arguments),
            draw.argumentOffset);
    }
}

// 셰이딩 타일을 칠하는 pass의 입력이다. view 하나의 base pass와 velocity pass가 같은 값을 쓴다
// (parameters만 pass마다 다르다).
struct TilePassInputs {
    const PolyteViewInputs* view = nullptr;
    const PolyteViewOutput* drawn = nullptr;
    const PolyteShadingOutput* tiles = nullptr;
    // 이 view의 bin이다. pass에 셰이더가 없는 bin은 건너뛴다.
    Span<const PolyteShadingBin> bins;
    const SharedConstantBindings* bindings = nullptr;
    const MeshPassParameters* parameters = nullptr;
    // 파란 잡음 시스템 텍스처(BlueNoise2D)다. voxel의 보이는 법선을 고른다(10.7절).
    GraphTexture blueNoise{};
    graphics::Viewport viewport{};
    graphics::ScissorRect scissor{};
};

struct TilePassTargets {
    Span<const GraphColorTarget> colors;
    // 다층 저장 base pass의 저장 이미지다(없으면 null).
    GraphTextureView layeredStorage{};
    // 로그에 적는 이름이다.
    StringView passName{};
};

// 머티리얼 깊이가 bin의 값과 같은 픽셀만 칠하는 상태다. 색 대상은 부르는 쪽이 채운다.
graphics::PipelineDesc TilePassState() noexcept;
// 셰이딩 타일을 읽어 draws를 그리는 pass를 넣는다. draws는 그래프 arena의 것이다. accesses에는
// 부르는 쪽이 inputs.parameters와 머티리얼 텍스처의 읽기를 미리 선언한다. 오류: 할당·그래프 기록
// 실패.
Result<void> AddTilePass(RenderGraph& graph, TraceScopeName& scope, const TilePassInputs& inputs,
                         const TilePassTargets& targets, Span<const Draw> draws,
                         GraphPassAccesses& accesses) noexcept;

} // namespace rocks::render::polyte_bins
