#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>

#include "RendererMaterialDraw.h"

// 셰이딩 bin마다 간접 그리기 하나를 내는 Polyte pass(base pass와 머티리얼 래스터)가 함께 쓰는
// 도구다(Docs/Design/Polyte 5.7절과 6.2.3절).
namespace rocks::render::polyte_bins {

// bin 하나의 그리기다(그래프 arena).
struct Draw {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderResourceMap* polyteMap = nullptr;
    MeshDrawConstants constants;
    uint64 argumentOffset = 0;
};

// Parameters는 pass의 Polyte 자원 구조체다.
template <typename Parameters>
struct PassRecord {
    Span<const Draw> draws;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    const Parameters* polyte = nullptr;
    GraphBuffer arguments{};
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
        commands.DrawIndirect(pass.Buffer(record.arguments), draw.argumentOffset);
    }
}

} // namespace rocks::render::polyte_bins
