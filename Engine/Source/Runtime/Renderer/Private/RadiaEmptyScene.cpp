#include "RadiaEmptyScene.h"

#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Shared/RadiaSceneLayout.h>

#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

// 표 넷이 함께 쓰는 0으로 채운 버퍼의 크기다. 가장 큰 항목 하나가 들어간다.
constexpr uint64 RadiaEmptyTableBytes = 64;

Result<void> CreateEmptyTables(RenderGraph& graph, RadiaSceneBinding& out) noexcept {
    const uint8 zeros[RadiaEmptyTableBytes] = {};
    graphics::BufferDesc desc;
    desc.size = RadiaEmptyTableBytes;
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, "RadiaEmptyTables");
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), Span<const uint8>(zeros)); !uploaded) {
        return uploaded;
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::RGBA32Uint;
    auto wide = graph.CreateBufferView(buffer.Value(), viewDesc);
    viewDesc.format = graphics::PixelFormat::RG32Uint;
    auto pages = graph.CreateBufferView(buffer.Value(), viewDesc);
    // 어느 행에도 카드가 없다. 이 행보다 뒤의 행은 버퍼의 크기로 거른다.
    const uint32 instance = RadiaNoMeshCards;
    auto instances =
        UploadUintBuffer(graph, Span<const uint32>(&instance, 1), "RadiaEmptyInstances");
    if (!wide || !pages || !instances) {
        return Result<void>::Failure(!wide    ? wide.Error()
                                     : !pages ? pages.Error()
                                              : instances.Error());
    }

    out.cards = wide.Value();
    out.meshCards = wide.Value();
    out.cardPages = wide.Value();
    out.pages = pages.Value();
    out.instances = instances.Value();
    // 수가 0이라 아무도 읽지 않지만 묶을 수는 있어야 한다.
    out.heightfields = instances.Value();
    out.atlasSize = 1;
    return Result<void>::Success();
}

} // namespace

Result<void> FillEmptyRadiaScene(RenderGraph& graph, RadiaProbeInputs& inputs) noexcept {
    if (auto created = CreateEmptyTables(graph, inputs.scene); !created) {
        return created;
    }

    auto black = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                            "RadiaEmptySurface");
    // tileSize가 0이라 아무것도 적지 않지만 쓰는 자리는 묶어야 한다.
    auto board = post_pass::CreateTexture(graph, IntVec2(1, 1), 1, graphics::PixelFormat::R32Uint,
                                          "RadiaEmptyFeedback", false);
    if (!black || !board) {
        return Result<void>::Failure(!black ? black.Error() : board.Error());
    }

    inputs.surface = RadiaSurfaceBinding{};
    inputs.surface.depth = black.Value();
    inputs.surface.size = 1;
    inputs.lighting = RadiaLightingBinding{};
    inputs.lighting.indirect = black.Value();
    inputs.lighting.final = black.Value();
    inputs.lighting.size = 1;
    inputs.feedback = RadiaFeedbackBinding{};
    inputs.feedback.board = board.Value();
    return Result<void>::Success();
}

} // namespace rocks::render
