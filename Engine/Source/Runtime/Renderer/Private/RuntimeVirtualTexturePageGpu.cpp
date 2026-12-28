#include <Renderer/RuntimeVirtualTexturePageGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/CopyTextureRegionPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <RendererShaders/VirtualTextureShaderParameters.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

#include "ComputeParametersPass.h"
#include "PersistentError.h"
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

bool IsCompressed(const RuntimeVirtualTextureLayout& layout) noexcept {
    return layout.compression == RuntimeVirtualTextureCompression::Bc ||
           layout.compression == RuntimeVirtualTextureCompression::Etc;
}

// 타일을 넣는 데 셰이더가 필요 없다.
constexpr uint32 NoStoreShader = NumericLimits<uint32>::Max();

// 정리하는 셰이더의 자리는 두 압축 다음이다.
constexpr uint32 FirstPackShader = VirtualTextureContentCount * 2;

// 타일을 넣는 셰이더의 자리다. 압축하는 것은 퍼뮤테이션 번호와 같다.
uint32 StoreShaderIndex(const RuntimeVirtualTextureShape& shape) noexcept {
    const VirtualTextureContent content = shape.values.content;
    if (IsCompressed(shape.layout)) {
        return RuntimeVirtualTextureCompressPermutation(
            content, shape.layout.compression == RuntimeVirtualTextureCompression::Etc);
    }

    return RuntimeVirtualTextureNeedsPacking(content)
               ? FirstPackShader + static_cast<uint32>(content)
               : NoStoreShader;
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
    Close();
    shaders_ = &shaders;
}

void RuntimeVirtualTexturePageGpu::Close() noexcept {
    shaders_ = nullptr;
    for (StoreShader& shader : store_) {
        shader = StoreShader{};
    }
}

bool RuntimeVirtualTexturePageGpu::IsOpen(const RuntimeVirtualTextureShape& shape) const noexcept {
    const uint32 index = StoreShaderIndex(shape);
    return shaders_ != nullptr && (index == NoStoreShader || store_[index].isOpen);
}

Result<RuntimeVirtualTexturePageGpu::StoreShader*>
RuntimeVirtualTexturePageGpu::StoreShaderFor(const RuntimeVirtualTextureShape& shape) noexcept {
    using ResultType = Result<StoreShader*>;
    if (shaders_ == nullptr) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    const uint32 index = StoreShaderIndex(shape);
    if (index == NoStoreShader) {
        return ResultType::Success(nullptr);
    }

    StoreShader& shader = store_[index];
    if (shader.error != ErrorCode::None) {
        return ResultType::Failure(shader.error);
    }

    if (shader.pass.map) {
        return ResultType::Success(&shader);
    }

    const bool isCompressed = index < FirstPackShader;
    const uint32 permutation = isCompressed ? index : index - FirstPackShader;
    const shader::ShaderTypeName& type = isCompressed ? RuntimeVirtualTextureCompressComputeType
                                                      : RuntimeVirtualTexturePackComputeType;
    auto opened =
        isCompressed
            ? OpenPass(*allocator_, *shaders_, type, permutation,
                       shader::ShaderParameterLayoutOf<RuntimeVirtualTextureCompressParameters>(),
                       CompressBindingNames())
            : OpenPass(*allocator_, *shaders_, type, permutation,
                       shader::ShaderParameterLayoutOf<RuntimeVirtualTexturePackParameters>(),
                       PackBindingNames());
    if (!opened) {
        if (IsPersistentError(opened.Error())) {
            shader.error = opened.Error();
            Log::Error(LogRenderer,
                       "Shader {Type} for runtime virtual textures of {Content} could not be "
                       "opened: {Error}. Cook the engine shaders again",
                       type.name, VirtualTextureContentName(shape.values.content),
                       ErrorCodeName(opened.Error()));
        }

        return ResultType::Failure(opened.Error());
    }

    shader.pass = Move(opened.Value());
    return ResultType::Success(&shader);
}

Result<void> RuntimeVirtualTexturePageGpu::Open(PipelineCache& cache,
                                                const RuntimeVirtualTextureShape& shape) noexcept {
    const auto opened = StoreShaderFor(shape);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    StoreShader* const shader = opened.Value();
    if (shader == nullptr || shader->isOpen) {
        return Result<void>::Success();
    }

    // 페이지를 그린 뒤에야 거부당하면 이미 이은 타일을 채울 수 없다. 만들기 전에 알아야 한다.
    ComputePipelineRequest request;
    request.set = shaders_;
    request.computeEntry = shader->pass.entry;
    request.state.bindings =
        IsCompressed(shape.layout) ? CompressBindingNames() : PackBindingNames();
    const auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        if (IsPersistentError(pipeline.Error())) {
            shader->error = pipeline.Error();
            Log::Error(LogRenderer,
                       "The {Pass} pipeline for runtime virtual textures of {Content} could not be "
                       "created: {Error}",
                       IsCompressed(shape.layout) ? "compression" : "packing",
                       VirtualTextureContentName(shape.values.content),
                       ErrorCodeName(pipeline.Error()));
        }

        return Result<void>::Failure(pipeline.Error());
    }

    shader->isOpen = true;
    return Result<void>::Success();
}

uint32 RuntimeVirtualTexturePageGpu::TakeFailures() noexcept {
    return platform::AtomicExchange(&failures_, 0u);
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
    PipelineCache& cache, RenderGraph& graph, const PostShaderPass& shader,
    const RuntimeVirtualTextureShape& shape, const RuntimeVirtualTexturePageTextures& textures,
    IntVec2 used, Sources& out) noexcept {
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
    return AddComputeParametersPass(
        graph, cache, *shaders_, shader.entry, *shader.map, CompressBindingNames(), parameters,
        static_cast<const NoComputeRootConstants*>(nullptr), groups, CompressPassName,
        "runtime virtual texture compression", &failures_);
}

Result<void> RuntimeVirtualTexturePageGpu::Pack(PipelineCache& cache, RenderGraph& graph,
                                                const PostShaderPass& shader,
                                                const RuntimeVirtualTextureShape& shape,
                                                const RuntimeVirtualTexturePageTextures& textures,
                                                IntVec2 used, Sources& out) noexcept {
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
                                    PackPassName, "runtime virtual texture packing", &failures_);
}

Result<void> RuntimeVirtualTexturePageGpu::AddStorePasses(
    PipelineCache& cache, const RuntimeVirtualTextureShape& shape,
    const VirtualTextureProduceContext& context, const RuntimeVirtualTexturePageTextures& textures,
    Span<const VirtualTexturePageTarget> pages) noexcept {
    const auto shader = StoreShaderFor(shape);
    if (!shader) {
        return Result<void>::Failure(shader.Error());
    }

    const RuntimeVirtualTexturePageGrid& grid = textures.grid;
    const VirtualTexturePoolLayout& pool = shape.layout.pool;
    const bool isCompressed = IsCompressed(shape.layout);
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
        if (auto compressed =
                Compress(cache, graph, shader.Value()->pass, shape, textures, used, sources);
            !compressed) {
            return compressed;
        }
    } else if (shader.Value() != nullptr) {
        if (auto packed = Pack(cache, graph, shader.Value()->pass, shape, textures, used, sources);
            !packed) {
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
