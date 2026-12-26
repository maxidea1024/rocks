#include <Core/Memory/FrameArena.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiRender/UiMaterialPass.h>

#include "UiMaterialGpu.h"

// UiLaneRenderer의 머티리얼 값 읽기다(Docs/Design/UiToolkit 41.11절 12항). 머티리얼 하나를 작은
// 부동소수점 대상에 그려 비동기로 읽는다.
namespace rocks::ui {

namespace {

TraceScopeName UiMaterialValuesPassName("UiMaterialValues");

constexpr graphics::PixelFormat MaterialValueFormat = graphics::PixelFormat::RGBA16Float;
// 그래프 하나의 할당은 작다(pass 하나, 버퍼 둘).
constexpr usize MaterialValueArenaBytes = 16 * 1024;
constexpr usize ValueQuadVertexCount = 4;
constexpr usize ValueQuadIndexCount = 6;

} // namespace

Result<render::GraphTexture>
UiLaneRenderer::AddMaterialValuesPass(render::RenderGraph& graph, graphics::Device& device,
                                      UiMaterialId material, uint32 width, uint32 height,
                                      const UiMaterialTime& time, bool& drawn) noexcept {
    using TextureResult = Result<render::GraphTexture>;
    DrawCommand command;
    command.indexCount = ValueQuadIndexCount;
    command.material = material;
    auto resolved = ResolveMaterial(graph, device, command, UiMaterialTargetKind::Window,
                                    MaterialValueFormat, {});
    if (!resolved) {
        return TextureResult::Failure(resolved.Error());
    }

    // 다른 머티리얼이나 단색의 값을 이 머티리얼의 값이라고 하지 않는다.
    const detail::UiMaterialBinding* binding = resolved.Value();
    if (binding->choice != UiMaterialChoice::Own) {
        return TextureResult::Failure(ErrorCode::DependencyFailed);
    }

    graphics::TextureDesc targetDesc;
    targetDesc.width = width;
    targetDesc.height = height;
    targetDesc.format = MaterialValueFormat;
    targetDesc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(targetDesc, "UiMaterialValues");
    graphics::BufferDesc bufferDesc;
    bufferDesc.usage = graphics::BufferUsage::Vertex;
    bufferDesc.size = ValueQuadVertexCount * sizeof(DrawVertex);
    auto vertices = graph.CreateBuffer(bufferDesc, "UiMaterialValueVertices");
    bufferDesc.usage = graphics::BufferUsage::Index;
    bufferDesc.size = ValueQuadIndexCount * sizeof(uint32);
    auto indices = graph.CreateBuffer(bufferDesc, "UiMaterialValueIndices");
    if (!target || !vertices || !indices) {
        return TextureResult::Failure(!target     ? target.Error()
                                      : !vertices ? vertices.Error()
                                                  : indices.Error());
    }

    const Vec2 size{static_cast<float>(width), static_cast<float>(height)};
    const Vec2 corners[ValueQuadVertexCount] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    DrawVertex quad[ValueQuadVertexCount];
    for (usize index = 0; index < ValueQuadVertexCount; ++index) {
        const Vec2 uv = corners[index];
        quad[index] = {{uv.x * size.x, uv.y * size.y},
                       uv,
                       LinearColor{1.0f, 1.0f, 1.0f, 1.0f},
                       Vec4{uv.x, uv.y, size.x, size.y}};
    }

    const uint32 order[ValueQuadIndexCount] = {0, 1, 2, 0, 2, 3};
    static_assert(IsTriviallyCopyableV<DrawVertex>);
    if (auto uploaded = graph.UploadBuffer(
            vertices.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(quad), sizeof(quad)));
        !uploaded) {
        return TextureResult::Failure(uploaded.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            indices.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(order), sizeof(order)));
        !uploaded) {
        return TextureResult::Failure(uploaded.Error());
    }

    render::GraphPassAccesses accesses(graph);
    accesses.RenderTarget(target.Value(), render::GraphLoadAction::Clear, {0, 0, 0, 0});
    accesses.Buffer(vertices.Value(), graphics::ResourceAccess::VertexOrIndex);
    accesses.Buffer(indices.Value(), graphics::ResourceAccess::VertexOrIndex);
    // 픽셀 → clip 변환이다(AddBatchPass와 같다).
    const Vec4 screen{2.0f / size.x, -2.0f / size.y, -1.0f, 1.0f};
    const UiMaterialConstants constants = MakeUiMaterialConstants(
        screen, width, height, binding->freezeTime ? UiMaterialTime{} : time, command);
    auto added = graph.AddPass(
        UiMaterialValuesPassName, render::GraphPassKind::Raster, render::GraphPassFlags::None,
        accesses,
        [binding, constants, size, width, height, vertexBuffer = vertices.Value(),
         indexBuffer = indices.Value(), drawn = &drawn](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport({0, 0, size.x, size.y, 0, 1});
            commands.SetScissor({0, 0, width, height});
            commands.SetPipeline(binding->pipeline);
            const graphics::VertexBufferBinding stream[] = {{pass.Buffer(vertexBuffer), 0}};
            commands.SetVertexBuffers(0, stream);
            commands.SetIndexBuffer(pass.Buffer(indexBuffer), graphics::IndexFormat::UInt32);
            *drawn =
                detail::RecordUiMaterialDraw(commands, *binding, constants, ValueQuadIndexCount, 0);
        });
    return added ? TextureResult::Success(target.Value()) : TextureResult::Failure(added.Error());
}

Result<uint64> UiLaneRenderer::ReadMaterialValues(render::RenderLaneContext& context,
                                                  UiMaterialId material, uint32 width,
                                                  uint32 height,
                                                  const UiMaterialTime& time) noexcept {
    using ReadResult = Result<uint64>;
    if (!IsOpen()) {
        return ReadResult::Failure(ErrorCode::NotReady);
    }

    if (width == 0 || height == 0) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    // 앞 프레임 뒤에 온 셰이더로 읽는다.
    FollowProjectShaders(context.Device());
    PrepareMaterialFrame(context);
    if (materials_.Find(material) == nullptr) {
        return ReadResult::Failure(ErrorCode::NotFound);
    }

    // 프레임 밖이라 프레임 slot의 arena가 없다.
    FrameArena arena(allocator_, {.blockBytes = MaterialValueArenaBytes});
    render::RenderGraphDesc desc;
    desc.device = &context.Device();
    desc.handles = &context.Handles();
    desc.pool = pool_.Get();
    desc.arena = &arena;
    desc.transientAliasing = pool_->Config().transientAliasing;
    desc.frame = lastFrame_;
    render::RenderHandle result;
    // 실행하는 동안 pass가 적는다.
    bool drawn = false;
    {
        render::RenderGraph graph(desc);
        auto target =
            AddMaterialValuesPass(graph, context.Device(), material, width, height, time, drawn);
        if (!target) {
            return ReadResult::Failure(target.Error());
        }

        auto exported = graph.ExportTexture(target.Value());
        if (!exported) {
            return ReadResult::Failure(exported.Error());
        }

        result = exported.Value();
        auto executed = graph.Execute();
        stats_.recordings += graph.Stats().recordings;
        if (!executed) {
            (void)context.Lane().Retire(result);
            return ReadResult::Failure(executed.Error());
        }
    }

    if (!drawn) {
        // 공유 샘플러를 걸지 못했다. 지운 색을 값으로 내주지 않는다.
        (void)context.Lane().Retire(result);
        return ReadResult::Failure(ErrorCode::DependencyFailed);
    }

    ++stats_.materialReads;
    // 둘 다 큐 맨 뒤에 게시되므로 복사가 반납보다 먼저다.
    auto readback = context.Lane().RequestReadback(result);
    (void)context.Lane().Retire(result);
    return readback;
}

} // namespace rocks::ui
