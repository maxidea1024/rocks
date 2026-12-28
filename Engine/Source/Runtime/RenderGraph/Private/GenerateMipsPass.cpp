#include <Core/Diagnostics/Log.h>
#include <RenderBase/MipGenerationRecord.h>
#include <RenderGraph/GenerateMipsPass.h>
#include <RenderGraph/GraphPassAccesses.h>

namespace rocks::render {

namespace {

inline constexpr LogCategory LogGenerateMipsPass{"RenderGraph.GenerateMips"};

TraceScopeName GenerateMipsPassName("GenerateMips");

// pass 하나의 값이다(그래프 arena에 복사된다). target은 compute만 쓴다.
struct MipPassRecord {
    MipGenerationPipeline pipeline;
    GenerateMipsConstants constants;
    GraphTextureView source;
    GraphTextureView target;
};

void ExecuteMipPass(GraphPassContext& pass, const MipPassRecord& record) noexcept {
    const bool compute = record.pipeline.path == MipGenerationPath::Compute;
    auto recorded = RecordMipGeneration(
        pass.Commands(), record.pipeline, record.constants, pass.View(record.source),
        compute ? pass.View(record.target) : graphics::TextureHandle{});
    if (!recorded) {
        Log::Error(LogGenerateMipsPass, "A mip could not be recorded: {Error}",
                   ErrorCodeName(recorded.Error()));
    }
}

Result<void> AddMipPass(RenderGraph& graph, GraphPassKind kind, const GraphPassAccesses& accesses,
                        const MipPassRecord& record) noexcept {
    auto added =
        graph.AddPass(GenerateMipsPassName, kind, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& pass) noexcept { ExecuteMipPass(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddComputeMip(RenderGraph& graph, const graphics::Device& device, GraphTexture texture,
                           const graphics::TextureDesc& desc, uint32 mip,
                           MipPassRecord record) noexcept {
    auto target = graph.CreateTextureView(texture, MipGenerationTargetView(mip));
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    record.target = target.Value();
    record.constants = MipGenerationConstants(device, desc, mip, 0, record.pipeline.filter);
    GraphPassAccesses accesses(graph);
    accesses.TextureView(record.source, graphics::ResourceAccess::SrvCompute)
        .TextureView(record.target, graphics::ResourceAccess::UavCompute);
    return AddMipPass(graph, GraphPassKind::Compute, accesses, record);
}

Result<void> AddRasterMip(RenderGraph& graph, const graphics::Device& device, GraphTexture texture,
                          const graphics::TextureDesc& desc, uint32 mip,
                          MipPassRecord record) noexcept {
    const uint32 slices = MipGenerationSlices(desc, mip);
    for (uint32 slice = 0; slice < slices; ++slice) {
        record.constants = MipGenerationConstants(device, desc, mip, slice, record.pipeline.filter);
        GraphColorTarget target;
        target.texture = texture;
        target.load = GraphLoadAction::DontCare;
        target.mipLevel = mip;
        target.slice = slice;
        GraphPassAccesses accesses(graph);
        accesses.TextureView(record.source, graphics::ResourceAccess::SrvGraphics)
            .ColorTarget(target);
        if (auto added = AddMipPass(graph, GraphPassKind::Raster, accesses, record); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

GraphImportOptions RenderTargetImportOptions(const graphics::TextureDesc& desc) noexcept {
    GraphImportOptions options;
    options.finalAccess =
        graphics::ResourceAccess::SrvGraphics | graphics::ResourceAccess::SrvCompute;
    options.mipLevels = desc.mipLevels;
    options.slices = graphics::TextureSliceCount(desc);
    options.depth = desc.dimension == graphics::TextureDimension::Texture3D ? desc.depth : 1u;
    return options;
}

Result<void> AddGenerateMipsPass(RenderGraph& graph, const graphics::Device& device,
                                 ShaderSet& shaders, PipelineCache& cache, GraphTexture texture,
                                 const graphics::TextureDesc& desc,
                                 MipGenerationFilter filter) noexcept {
    auto path = SelectMipGenerationPath(device, desc);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    return AddGenerateMipsPass(graph, device, shaders, cache, texture, desc, filter, path.Value());
}

Result<void> AddGenerateMipsPass(RenderGraph& graph, const graphics::Device& device,
                                 ShaderSet& shaders, PipelineCache& cache, GraphTexture texture,
                                 const graphics::TextureDesc& desc, MipGenerationFilter filter,
                                 MipGenerationPath path) noexcept {
    // 파이프라인은 여기서 얻는다. pass의 기록 함수는 다른 스레드에서 돌 수 있다.
    auto pipeline = PrepareMipGeneration(device, shaders, cache, desc, filter, path);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    MipPassRecord record;
    record.pipeline = pipeline.Value();
    for (uint32 mip = 1; mip < desc.mipLevels; ++mip) {
        auto source = graph.CreateTextureView(texture, MipGenerationSourceView(mip));
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        record.source = source.Value();
        auto added = path == MipGenerationPath::Compute
                         ? AddComputeMip(graph, device, texture, desc, mip, record)
                         : AddRasterMip(graph, device, texture, desc, mip, record);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
