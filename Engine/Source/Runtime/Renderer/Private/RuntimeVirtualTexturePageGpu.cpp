#include <Renderer/RuntimeVirtualTexturePageGpu.h>

#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderGraph/CopyTextureRegionPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <RendererShaders/VirtualTextureShaderParameters.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

using post_pass::CreateTarget;
using post_pass::OpenPass;
using post_pass::PassTarget;

TraceScopeName CompressPassName("Renderer.RuntimeVirtualTextureCompress");
TraceScopeName PackPassName("Renderer.RuntimeVirtualTexturePack");
TraceScopeName CopyPassName("Renderer.RuntimeVirtualTextureCopy");

// BC와 ETC의 블록 한 변이다(texel).
constexpr int32 BlockSide = 4;
constexpr uint8 SmallBlockBytes = 8;

constexpr const char* TargetLabels[RuntimeVirtualTextureMaxTargets] = {
    "RuntimeVirtualTexturePages0", "RuntimeVirtualTexturePages1", "RuntimeVirtualTexturePages2"};
constexpr const char* LayerLabels[VirtualTextureMaxLayers] = {
    "RuntimeVirtualTextureLayer0", "RuntimeVirtualTextureLayer1", "RuntimeVirtualTextureLayer2"};

graphics::PipelineBindingNames CompressBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "runtimeVirtualTextureSmallBlocks";
    names.writableTextures[1] = "runtimeVirtualTextureLargeBlocks0";
    names.writableTextures[2] = "runtimeVirtualTextureLargeBlocks1";
    names.writableTextures[3] = "runtimeVirtualTextureLargeBlocks2";
    return names;
}

graphics::PipelineBindingNames PackBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "runtimeVirtualTextureLayer0";
    names.writableTextures[1] = "runtimeVirtualTextureLayer1";
    names.writableTextures[2] = "runtimeVirtualTextureLayer2";
    return names;
}

void BindTargets(const RuntimeVirtualTexturePageTextures& textures,
                 RuntimeVirtualTextureTargetResources& out) noexcept {
    out.target0.texture = textures.textures[0];
    out.target1.texture = textures.textures[1];
    out.target2.texture = textures.textures[2];
}

Result<void> OpenOnce(Allocator& allocator, ShaderSet& shaders, const shader::ShaderTypeName& type,
                      uint32 permutation, const shader::ShaderParameterLayout& layout,
                      const graphics::PipelineBindingNames& names, PostShaderPass& pass) noexcept {
    if (pass.map) {
        return Result<void>::Success();
    }

    auto opened = OpenPass(allocator, shaders, type, permutation, layout, names);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    pass = Move(opened.Value());
    return Result<void>::Success();
}

} // namespace

void RuntimeVirtualTexturePageTextures::Declare(GraphPassAccesses& accesses,
                                                bool clear) const noexcept {
    for (uint32 index = 0; index < targets.count; ++index) {
        accesses.RenderTarget(textures[index],
                              clear ? GraphLoadAction::Clear : GraphLoadAction::DontCare,
                              targets.clears[index]);
    }
}

void RuntimeVirtualTexturePageGpu::SetShaders(ShaderSet& shaders) noexcept {
    shaders_ = &shaders;
    for (PostShaderPass& pass : compress_) {
        pass = PostShaderPass{};
    }

    for (PostShaderPass& pass : pack_) {
        pass = PostShaderPass{};
    }
}

Result<RuntimeVirtualTexturePageTextures> RuntimeVirtualTexturePageGpu::CreateTextures(
    RenderGraph& graph, const RuntimeVirtualTexturePageGrid& grid,
    const RuntimeVirtualTexturePageTargets& targets) noexcept {
    using ResultType = Result<RuntimeVirtualTexturePageTextures>;
    if (grid.IsEmpty() || targets.count == 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    RuntimeVirtualTexturePageTextures out;
    out.grid = grid;
    out.targets = targets;
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(grid.Size().x);
    desc.height = static_cast<uint32>(grid.Size().y);
    desc.usage = graphics::TextureUsage::RenderTarget;
    for (uint32 index = 0; index < targets.count; ++index) {
        desc.format = targets.formats[index];
        auto texture = graph.CreateTexture(desc, TargetLabels[index]);
        if (!texture) {
            return ResultType::Failure(texture.Error());
        }

        out.textures[index] = texture.Value();
    }

    return ResultType::Success(out);
}

Result<void> RuntimeVirtualTexturePageGpu::Compress(
    PipelineCache& cache, RenderGraph& graph, const RuntimeVirtualTextureShape& shape,
    const RuntimeVirtualTexturePageTextures& textures, IntVec2 used, Sources& out) noexcept {
    const bool isEtc = shape.layout.compression == RuntimeVirtualTextureCompression::Etc;
    const uint32 permutation =
        RuntimeVirtualTextureCompressPermutation(shape.values.content, isEtc);
    PostShaderPass& shader = compress_[permutation];
    if (auto opened =
            OpenOnce(*allocator_, *shaders_, RuntimeVirtualTextureCompressComputeType, permutation,
                     shader::ShaderParameterLayoutOf<RuntimeVirtualTextureCompressParameters>(),
                     CompressBindingNames(), shader);
        !opened) {
        return opened;
    }

    auto* parameters = graph.AllocateParameters<RuntimeVirtualTextureCompressParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    BindTargets(textures, parameters->pageTargets);
    GraphTextureView* const largeBlocks[VirtualTextureMaxLayers] = {
        &parameters->runtimeVirtualTextureLargeBlocks0.view,
        &parameters->runtimeVirtualTextureLargeBlocks1.view,
        &parameters->runtimeVirtualTextureLargeBlocks2.view};
    const IntVec2 gridSize = textures.grid.Size();
    const IntVec2 blocks(gridSize.x / BlockSide, gridSize.y / BlockSide);
    for (uint32 layer = 0; layer < shape.layout.pool.layerCount; ++layer) {
        const bool isSmall =
            graphics::GetPixelFormatInfo(shape.layout.pool.layers[layer]).blockBytes ==
            SmallBlockBytes;
        auto target = CreateTarget(graph, true, blocks,
                                   isSmall ? graphics::PixelFormat::RGBA16Uint
                                           : graphics::PixelFormat::RGBA32Uint,
                                   LayerLabels[layer]);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        GraphTextureView& view =
            isSmall ? parameters->runtimeVirtualTextureSmallBlocks.view : *largeBlocks[layer];
        view = target.Value().write;
        out.layers[layer] = target.Value().texture;
    }

    out.blockSide = BlockSide;
    const ComputeGroupCount groups = GroupCountFor(
        static_cast<uint32>(used.x / BlockSide), static_cast<uint32>(used.y / BlockSide),
        static_cast<uint32>(RuntimeVirtualTextureCompressGroupWidth),
        static_cast<uint32>(RuntimeVirtualTextureCompressGroupHeight));
    return AddComputeParametersPass(graph, cache, *shaders_, shader.entry, *shader.map,
                                    CompressBindingNames(), parameters,
                                    static_cast<const NoComputeRootConstants*>(nullptr), groups,
                                    CompressPassName, "runtime virtual texture compression");
}

Result<void> RuntimeVirtualTexturePageGpu::Pack(PipelineCache& cache, RenderGraph& graph,
                                                const RuntimeVirtualTextureShape& shape,
                                                const RuntimeVirtualTexturePageTextures& textures,
                                                IntVec2 used, Sources& out) noexcept {
    const uint32 permutation = static_cast<uint32>(shape.values.content);
    PostShaderPass& shader = pack_[permutation];
    if (auto opened =
            OpenOnce(*allocator_, *shaders_, RuntimeVirtualTexturePackComputeType, permutation,
                     shader::ShaderParameterLayoutOf<RuntimeVirtualTexturePackParameters>(),
                     PackBindingNames(), shader);
        !opened) {
        return opened;
    }

    auto* parameters = graph.AllocateParameters<RuntimeVirtualTexturePackParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    BindTargets(textures, parameters->pageTargets);
    GraphTextureView* const layers[VirtualTextureMaxLayers] = {
        &parameters->runtimeVirtualTextureLayer0.view,
        &parameters->runtimeVirtualTextureLayer1.view,
        &parameters->runtimeVirtualTextureLayer2.view};
    for (uint32 layer = 0; layer < shape.layout.pool.layerCount; ++layer) {
        auto target = CreateTarget(graph, true, textures.grid.Size(),
                                   graphics::PixelFormat::RGBA8Unorm, LayerLabels[layer]);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        *layers[layer] = target.Value().write;
        out.layers[layer] = target.Value().texture;
    }

    constexpr uint32 GroupSize = static_cast<uint32>(RuntimeVirtualTexturePackGroupSize);
    const ComputeGroupCount groups = GroupCountFor(
        static_cast<uint32>(used.x), static_cast<uint32>(used.y), GroupSize, GroupSize);
    return AddComputeParametersPass(graph, cache, *shaders_, shader.entry, *shader.map,
                                    PackBindingNames(), parameters,
                                    static_cast<const NoComputeRootConstants*>(nullptr), groups,
                                    PackPassName, "runtime virtual texture packing");
}

Result<void> RuntimeVirtualTexturePageGpu::AddStorePasses(
    PipelineCache& cache, const RuntimeVirtualTextureShape& shape,
    const VirtualTextureProduceContext& context, const RuntimeVirtualTexturePageTextures& textures,
    Span<const VirtualTexturePageTarget> pages) noexcept {
    if (shaders_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const RuntimeVirtualTexturePageGrid& grid = textures.grid;
    const VirtualTexturePoolLayout& pool = shape.layout.pool;
    const bool isCompressed = shape.layout.compression == RuntimeVirtualTextureCompression::Bc ||
                              shape.layout.compression == RuntimeVirtualTextureCompression::Etc;
    const int32 paddedTileSize = static_cast<int32>(pool.PaddedTileSize());
    if (pages.IsEmpty() || pages.Size() > static_cast<usize>(grid.cells.x * grid.cells.y) ||
        grid.cellSize != paddedTileSize || pool.layerCount == 0 ||
        pool.layerCount > VirtualTextureMaxLayers || context.layers.Size() != pool.layerCount ||
        (isCompressed && paddedTileSize % BlockSide != 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = context.graph;
    const IntVec2 used = grid.UsedSize(static_cast<uint32>(pages.Size()));
    Sources sources;
    if (isCompressed) {
        if (auto compressed = Compress(cache, graph, shape, textures, used, sources); !compressed) {
            return compressed;
        }
    } else if (RuntimeVirtualTextureNeedsPacking(shape.values.content)) {
        if (auto packed = Pack(cache, graph, shape, textures, used, sources); !packed) {
            return packed;
        }
    } else {
        // target의 번호가 layer의 번호다.
        if (textures.targets.count != pool.layerCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 layer = 0; layer < pool.layerCount; ++layer) {
            sources.layers[layer] = textures.textures[layer];
        }
    }

    auto regions = graph.Arena().TryNewArray<graphics::TextureCopyRegion>(pages.Size());
    if (!regions) {
        return Result<void>::Failure(regions.Error());
    }

    const int32 blockSide = sources.blockSide;
    for (usize index = 0; index < pages.Size(); ++index) {
        const IntVec2 origin = grid.Origin(static_cast<uint32>(index));
        graphics::TextureCopyRegion& region = regions.Value()[index];
        region.sourceOffset = IntVec2(origin.x / blockSide, origin.y / blockSide);
        region.destinationOffset = context.TileOrigin(pages[index].tile);
        region.size = IntVec2(paddedTileSize / blockSide, paddedTileSize / blockSide);
    }

    for (uint32 layer = 0; layer < pool.layerCount; ++layer) {
        auto copied = AddCopyTextureRegionPass(
            graph, CopyPassName, context.layers[layer], sources.layers[layer],
            Span<const graphics::TextureCopyRegion>(regions.Value().Data(), pages.Size()));
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
