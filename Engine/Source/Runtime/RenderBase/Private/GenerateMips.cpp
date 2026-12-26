#include <Graphics/ShaderBindings.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/GenerateMips.h>
#include <RenderBase/MipGenerationRecord.h>
#include <RenderBase/UtilityShaderTypes.h>

// 밉 생성 도우미다(Docs/Design/EngineShaders 14.4절 5항·14.5절 2항).
namespace rocks::render {

namespace {

using graphics::TextureDimension;

// 텍스처 하나가 가질 수 있는 mip 수 상한(한 변 2^31까지)이다. view 배열 크기에 쓴다.
constexpr uint32 MaxGeneratedMips = 32;
// compute 그룹 크기(GenerateMips.rsf와 같다)다.
constexpr uint32 ComputeGroupSide2D = 8;
constexpr uint32 ComputeGroupSide3D = 4;

// compute 경로의 차원 퍼뮤테이션 값이다(받지 않는 차원은 false).
bool ComputeDimensionOf(TextureDimension dimension, GenerateMipsComputeDimension& out) noexcept {
    switch (dimension) {
    case TextureDimension::Texture2D:
        out = GenerateMipsComputeDimension::Texture2D;
        return true;
    case TextureDimension::Texture2DArray:
        out = GenerateMipsComputeDimension::Texture2DArray;
        return true;
    case TextureDimension::Texture3D:
        out = GenerateMipsComputeDimension::Texture3D;
        return true;
    default:
        return false;
    }
}

// raster 경로의 원본 차원 퍼뮤테이션 값이다(받지 않는 차원은 false).
bool PixelDimensionOf(TextureDimension dimension, GenerateMipsPixelDimension& out) noexcept {
    switch (dimension) {
    case TextureDimension::Texture2D:
        out = GenerateMipsPixelDimension::Texture2D;
        return true;
    case TextureDimension::Texture2DArray:
        out = GenerateMipsPixelDimension::Texture2DArray;
        return true;
    case TextureDimension::TextureCube:
        out = GenerateMipsPixelDimension::TextureCube;
        return true;
    case TextureDimension::Texture3D:
        out = GenerateMipsPixelDimension::Texture3D;
        return true;
    default:
        return false;
    }
}

// compute 경로의 storage image 형식이다(float 계열, GLES는 core 형식만 — 셰이더 거르기와 같다).
bool ComputeFormatOf(const graphics::Device& device, graphics::PixelFormat format,
                     StorageImageFormat& out) noexcept {
    const Result<StorageImageFormat> storage = StorageImageFormatOf(format);
    if (!storage || !IsFloatStorageImageFormat(storage.Value())) {
        return false;
    }

    if (device.Info().backend == graphics::Backend::OpenGL &&
        static_cast<uint32>(storage.Value()) >= GlesStorageImageFormatCount) {
        return false;
    }

    out = storage.Value();
    return true;
}

// view들을 모두 Retire한다.
void RetireViews(graphics::Device& device, graphics::TextureHandle* views, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (!views[index].IsNull()) {
            device.Retire(views[index]);
            views[index] = {};
        }
    }
}

// texture의 mip 하나(모든 slice)를 after로 바꾸는 전이다.
graphics::ResourceTransition MipTransition(graphics::TextureHandle texture, uint32 mip,
                                           graphics::ResourceAccess after) noexcept {
    graphics::ResourceTransition transition;
    transition.texture = texture;
    transition.range.firstMip = mip;
    transition.range.mipCount = 1;
    transition.after = after;
    return transition;
}

// raster pass 밖에서 mip 하나를 셰이더 읽기로 바꾼다. 그리는 pass 안에서는 전이할 수 없다.
Result<void> MakeMipReadable(graphics::Device& device, graphics::TextureHandle texture,
                             uint32 mip) noexcept {
    auto frame = device.BeginPass(graphics::PassDesc{});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    const graphics::ResourceTransition transition =
        MipTransition(texture, mip, graphics::ResourceAccess::SrvGraphics);
    frame.Value()->Transition(Span<const graphics::ResourceTransition>(&transition, 1));
    auto ended = device.EndFrame();
    return ended ? Result<void>::Success() : Result<void>::Failure(ended.Error());
}

Result<void> GenerateCompute(graphics::Device& device, const MipGenerationPipeline& pipeline,
                             graphics::TextureHandle texture,
                             const graphics::TextureDesc& desc) noexcept {
    graphics::TextureHandle views[MaxGeneratedMips * 2] = {};
    uint32 viewCount = 0;
    auto frame = device.BeginPass(graphics::PassDesc{});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    Result<void> result = Result<void>::Success();
    for (uint32 mip = 1; mip < desc.mipLevels && result; ++mip) {
        auto read = device.CreateTextureView(texture, MipGenerationSourceView(mip));
        auto write = device.CreateTextureView(texture, MipGenerationTargetView(mip));
        if (read) {
            views[viewCount++] = read.Value();
        }

        if (write) {
            views[viewCount++] = write.Value();
        }

        if (!read || !write) {
            result = Result<void>::Failure(!read ? read.Error() : write.Error());
            break;
        }

        const graphics::ResourceTransition transitions[2] = {
            MipTransition(texture, mip - 1, graphics::ResourceAccess::SrvCompute),
            MipTransition(texture, mip, graphics::ResourceAccess::UavCompute)};
        frame.Value()->Transition(Span<const graphics::ResourceTransition>(transitions, 2));
        result = RecordMipGeneration(*frame.Value(), pipeline,
                                     MipGenerationConstants(device, desc, mip, 0, pipeline.filter),
                                     read.Value(), write.Value());
    }

    graphics::ResourceTransition readable;
    readable.texture = texture;
    readable.after = graphics::ResourceAccess::SrvGraphics;
    frame.Value()->Transition(Span<const graphics::ResourceTransition>(&readable, 1));
    auto ended = device.EndFrame();
    RetireViews(device, views, viewCount);
    if (!result) {
        return result;
    }

    return ended ? Result<void>::Success() : Result<void>::Failure(ended.Error());
}

Result<void> GenerateRaster(graphics::Device& device, const MipGenerationPipeline& pipeline,
                            graphics::TextureHandle texture,
                            const graphics::TextureDesc& desc) noexcept {
    for (uint32 mip = 1; mip < desc.mipLevels; ++mip) {
        if (auto readable = MakeMipReadable(device, texture, mip - 1); !readable) {
            return readable;
        }

        auto read = device.CreateTextureView(texture, MipGenerationSourceView(mip));
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const uint32 slices = MipGenerationSlices(desc, mip);
        Result<void> result = Result<void>::Success();
        for (uint32 slice = 0; slice < slices && result; ++slice) {
            graphics::PassDesc pass;
            pass.colorCount = 1;
            pass.colors[0].texture = texture;
            pass.colors[0].load = graphics::LoadAction::DontCare;
            pass.colors[0].mipLevel = mip;
            pass.colors[0].slice = slice;
            auto frame = device.BeginPass(pass);
            if (!frame) {
                result = Result<void>::Failure(frame.Error());
                break;
            }

            result = RecordMipGeneration(
                *frame.Value(), pipeline,
                MipGenerationConstants(device, desc, mip, slice, pipeline.filter), read.Value(),
                {});
            auto ended = device.EndFrame();
            if (result && !ended) {
                result = Result<void>::Failure(ended.Error());
            }
        }

        device.Retire(read.Value());
        if (!result) {
            return result;
        }
    }

    return MakeMipReadable(device, texture, desc.mipLevels - 1);
}

} // namespace

bool CanGenerateMips(const graphics::Device& device, const graphics::TextureDesc& desc,
                     MipGenerationPath path) noexcept {
    if (desc.mipLevels < 2 || desc.mipLevels > MaxGeneratedMips || desc.sampleCount != 1) {
        return false;
    }

    const graphics::PixelFormatCaps caps = device.GetPixelFormatCaps(desc.format);
    if (path == MipGenerationPath::Compute) {
        GenerateMipsComputeDimension dimension = GenerateMipsComputeDimension::Texture2D;
        StorageImageFormat format = StorageImageFormat::Rgba8;
        return graphics::HasTextureUsage(desc.usage, graphics::TextureUsage::Storage) &&
               ComputeDimensionOf(desc.dimension, dimension) &&
               ComputeFormatOf(device, desc.format, format) &&
               graphics::HasPixelFormatCaps(caps, graphics::PixelFormatCaps::Sampled |
                                                      graphics::PixelFormatCaps::StorageWrite);
    }

    GenerateMipsPixelDimension dimension = GenerateMipsPixelDimension::Texture2D;
    return graphics::HasTextureUsage(desc.usage, graphics::TextureUsage::RenderTarget) &&
           PixelDimensionOf(desc.dimension, dimension) &&
           graphics::HasPixelFormatCaps(caps, graphics::PixelFormatCaps::Sampled |
                                                  graphics::PixelFormatCaps::RenderTarget);
}

Result<MipGenerationPath> SelectMipGenerationPath(const graphics::Device& device,
                                                  const graphics::TextureDesc& desc) noexcept {
    if (desc.mipLevels < 2 || desc.sampleCount != 1) {
        return Result<MipGenerationPath>::Failure(ErrorCode::InvalidArgument);
    }

    if (CanGenerateMips(device, desc, MipGenerationPath::Compute)) {
        return Result<MipGenerationPath>::Success(MipGenerationPath::Compute);
    }

    if (CanGenerateMips(device, desc, MipGenerationPath::Raster)) {
        return Result<MipGenerationPath>::Success(MipGenerationPath::Raster);
    }

    return Result<MipGenerationPath>::Failure(ErrorCode::Unsupported);
}

graphics::TextureViewDesc MipGenerationSourceView(uint32 destinationMip) noexcept {
    graphics::TextureViewDesc view;
    view.firstMip = destinationMip - 1;
    view.mipCount = 1;
    return view;
}

graphics::TextureViewDesc MipGenerationTargetView(uint32 destinationMip) noexcept {
    graphics::TextureViewDesc view;
    view.firstMip = destinationMip;
    view.mipCount = 1;
    view.access = graphics::ViewAccess::ReadWrite;
    return view;
}

uint32 MipGenerationSlices(const graphics::TextureDesc& desc, uint32 destinationMip) noexcept {
    return desc.dimension == TextureDimension::Texture3D
               ? graphics::MipExtent(desc.depth, destinationMip)
               : graphics::TextureSliceCount(desc);
}

GenerateMipsConstants MipGenerationConstants(const graphics::Device& device,
                                             const graphics::TextureDesc& desc,
                                             uint32 destinationMip, uint32 slice,
                                             MipGenerationFilter filter) noexcept {
    const uint32 sourceMip = destinationMip - 1;
    const bool volume = desc.dimension == TextureDimension::Texture3D;
    GenerateMipsConstants constants;
    constants.source.x = graphics::MipExtent(desc.width, sourceMip);
    constants.source.y = graphics::MipExtent(desc.height, sourceMip);
    constants.source.z = volume ? graphics::MipExtent(desc.depth, sourceMip) : 1u;
    constants.source.w = graphics::TextureViewBaseMip(device.Caps().features,
                                                      MipGenerationSourceView(destinationMip));
    constants.destination.x = graphics::MipExtent(desc.width, destinationMip);
    constants.destination.y = graphics::MipExtent(desc.height, destinationMip);
    constants.destination.z = volume ? graphics::MipExtent(desc.depth, destinationMip) : 1u;
    constants.destination.w = slice;
    constants.options.x = static_cast<uint32>(filter);
    return constants;
}

Result<MipGenerationPipeline> PrepareMipGeneration(const graphics::Device& device, ShaderSet& set,
                                                   PipelineCache& cache,
                                                   const graphics::TextureDesc& desc,
                                                   MipGenerationFilter filter,
                                                   MipGenerationPath path) noexcept {
    using Out = Result<MipGenerationPipeline>;
    if (!CanGenerateMips(device, desc, path)) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    MipGenerationPipeline out;
    out.path = path;
    out.filter = filter;
    out.cube = desc.dimension == TextureDimension::TextureCube;
    out.volume = desc.dimension == TextureDimension::Texture3D;
    out.layers = out.volume ? 1u : graphics::TextureSliceCount(desc);
    const bool compute = path == MipGenerationPath::Compute;
    GenerateMipsComputeDimension computeDimension = GenerateMipsComputeDimension::Texture2D;
    GenerateMipsPixelDimension pixelDimension = GenerateMipsPixelDimension::Texture2D;
    StorageImageFormat format = StorageImageFormat::Rgba8;
    if (compute) {
        (void)ComputeDimensionOf(desc.dimension, computeDimension);
        (void)ComputeFormatOf(device, desc.format, format);
    } else {
        (void)PixelDimensionOf(desc.dimension, pixelDimension);
    }

    auto entry = set.FindEntry(compute ? GenerateMipsComputeType.hash : GenerateMipsPixelType.hash,
                               shader::NoVertexInputType,
                               compute ? GenerateMipsComputePermutation(computeDimension, format)
                                       : GenerateMipsPixelPermutation(pixelDimension));
    if (!entry) {
        return Out::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* layout = set.BindingLayout(entry.Value());
    auto sourceSlot = layout != nullptr ? graphics::FindTextureSlot(*layout, MipSourceName)
                                        : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!sourceSlot) {
        return Out::Failure(sourceSlot.Error());
    }

    out.sourceSlot = sourceSlot.Value();
    if (compute) {
        ComputePipelineRequest request;
        request.set = &set;
        request.computeEntry = entry.Value();
        request.state.drawConstantBytes = sizeof(GenerateMipsConstants);
        request.state.bindings.writableTextures[0] = MipTargetName;
        auto pipeline = cache.FindOrCreate(request);
        if (!pipeline) {
            return Out::Failure(pipeline.Error());
        }

        out.pipeline = pipeline.Value();
        return Out::Success(out);
    }

    if (out.cube) {
        auto samplerSlot = graphics::FindSamplerSlot(*layout, "MipSourceSampler");
        if (!samplerSlot) {
            return Out::Failure(samplerSlot.Error());
        }

        out.samplerSlot = samplerSlot.Value();
    }

    auto request = FullscreenPipelineRequest(set, entry.Value(), desc.format);
    if (!request) {
        return Out::Failure(request.Error());
    }

    request.Value().state.drawConstantBytes = sizeof(GenerateMipsConstants);
    auto pipeline = cache.FindOrCreate(request.Value());
    if (!pipeline) {
        return Out::Failure(pipeline.Error());
    }

    out.pipeline = pipeline.Value();
    return Out::Success(out);
}

Result<void> RecordMipGeneration(graphics::CommandContext& commands,
                                 const MipGenerationPipeline& pipeline,
                                 const GenerateMipsConstants& constants,
                                 graphics::TextureHandle source,
                                 graphics::TextureHandle target) noexcept {
    const bool compute = pipeline.path == MipGenerationPath::Compute;
    commands.SetPipeline(pipeline.pipeline);
    commands.SetTexture(compute ? graphics::ShaderStage::Compute : graphics::ShaderStage::Pixel,
                        pipeline.sourceSlot, source);
    if (compute) {
        commands.SetWritableTexture(0, target);
    } else if (pipeline.cube) {
        // texel 중심 방향을 점으로 읽어 그 texel 하나를 고른다.
        graphics::SamplerDesc point;
        point.filter = graphics::Filter::Point;
        point.addressU = graphics::AddressMode::Clamp;
        point.addressV = graphics::AddressMode::Clamp;
        point.addressW = graphics::AddressMode::Clamp;
        if (auto bound =
                commands.SetSampler(graphics::ShaderStage::Pixel, pipeline.samplerSlot, &point);
            !bound) {
            return bound;
        }
    }

    if (auto bound = commands.SetDrawConstants(graphics::DrawConstantBytes(constants)); !bound) {
        return bound;
    }

    if (!compute) {
        DrawFullscreenTriangle(commands);
        return Result<void>::Success();
    }

    const ComputeGroupCount groups =
        pipeline.volume ? GroupCountFor(constants.destination.x, constants.destination.y,
                                        constants.destination.z, ComputeGroupSide3D,
                                        ComputeGroupSide3D, ComputeGroupSide3D)
                        : GroupCountFor(constants.destination.x, constants.destination.y,
                                        pipeline.layers, ComputeGroupSide2D, ComputeGroupSide2D, 1);
    if (!groups.IsEmpty()) {
        commands.Dispatch(groups.x, groups.y, groups.z);
    }

    return Result<void>::Success();
}

Result<void> GenerateMips(graphics::Device& device, ShaderSet& set, PipelineCache& cache,
                          graphics::TextureHandle texture, const graphics::TextureDesc& desc,
                          MipGenerationFilter filter, MipGenerationPath path) noexcept {
    if (desc.mipLevels < 2) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = PrepareMipGeneration(device, set, cache, desc, filter, path);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    return path == MipGenerationPath::Compute
               ? GenerateCompute(device, pipeline.Value(), texture, desc)
               : GenerateRaster(device, pipeline.Value(), texture, desc);
}

Result<void> GenerateMips(graphics::Device& device, ShaderSet& set, PipelineCache& cache,
                          graphics::TextureHandle texture, const graphics::TextureDesc& desc,
                          MipGenerationFilter filter) noexcept {
    auto path = SelectMipGenerationPath(device, desc);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    return GenerateMips(device, set, cache, texture, desc, filter, path.Value());
}

} // namespace rocks::render
