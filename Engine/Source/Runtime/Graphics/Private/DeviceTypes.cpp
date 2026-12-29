#include <Base/Checked.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/ResourceAccess.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

namespace rocks::graphics {

namespace {

// 마지막으로 나눠 준 장치 incarnation 번호다.
uint64 lastDeviceEpoch = 0;

} // namespace

uint64 NewDeviceEpoch() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&lastDeviceEpoch, 1) + 1;
}

const char* ShaderCodeKindName(ShaderCodeKind kind) noexcept {
    switch (kind) {
    case ShaderCodeKind::Dxil:
        return "Dxil";
    case ShaderCodeKind::Dxbc:
        return "Dxbc";
    case ShaderCodeKind::Spirv:
        return "Spirv";
    case ShaderCodeKind::Essl:
        return "Essl";
    case ShaderCodeKind::Metallib:
        return "Metallib";
    }

    return "Unknown";
}

Result<void> ValidateVertexLayout(const VertexLayout& layout) noexcept {
    if (layout.attributes.Size() > MaxVertexAttributes ||
        layout.streams.Size() > MaxVertexStreams) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const VertexStream& stream : layout.streams) {
        if (stream.stride == 0 || stream.stride > MaxVertexStride ||
            stream.stride % VertexLayoutAlignment != 0 ||
            (stream.stepRate != VertexStepRate::Vertex &&
             stream.stepRate != VertexStepRate::Instance)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    uint32 locations = 0;
    uint32 usedStreams = 0;
    for (const VertexAttribute& attribute : layout.attributes) {
        const uint32 size = VertexFormatSize(attribute.format);
        if (attribute.location >= MaxVertexAttributes || size == 0 ||
            attribute.stream >= layout.streams.Size() ||
            attribute.offset > MaxVertexAttributeOffset ||
            attribute.offset % VertexLayoutAlignment != 0 ||
            (locations & (1u << attribute.location)) != 0 ||
            attribute.offset + size > layout.streams[attribute.stream].stride) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        locations |= 1u << attribute.location;
        usedStreams |= 1u << attribute.stream;
    }

    // 선언한 stream마다 속성이 하나 이상 있어야 한다.
    const uint32 declared = layout.streams.Size() == 0 ? 0u : (1u << layout.streams.Size()) - 1u;
    if (usedStreams != declared) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<PixelFormat> ResolveTextureViewFormat(PixelFormat texture,
                                             const TextureViewDesc& desc) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(texture);
    if (!IsValidPixelFormat(texture) || desc.plane >= info.planeCount ||
        !IsValidChannelSwizzle(desc.swizzle)) {
        return Result<PixelFormat>::Failure(ErrorCode::InvalidArgument);
    }
    if (info.planeCount == 2) {
        const PixelFormat planeFormat = info.planes[desc.plane].format;
        if (desc.format != PixelFormat::Unknown && desc.format != planeFormat) {
            return Result<PixelFormat>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<PixelFormat>::Success(planeFormat);
    }
    if (desc.format == PixelFormat::Unknown || desc.format == texture) {
        return Result<PixelFormat>::Success(texture);
    }
    if (info.srgbPair != PixelFormat::Unknown && desc.format == info.srgbPair) {
        return Result<PixelFormat>::Success(info.srgbPair);
    }

    return Result<PixelFormat>::Failure(ErrorCode::InvalidArgument);
}

Result<PixelFormat> ResolveTextureViewFormat(PixelFormat texture, const TextureViewDesc& desc,
                                             bool comparisonSampler) noexcept {
    auto resolved = ResolveTextureViewFormat(texture, desc);
    if (!resolved || !comparisonSampler) {
        return resolved;
    }

    const PixelFormatKind kind = GetPixelFormatInfo(resolved.Value()).kind;
    if (kind != PixelFormatKind::Depth && kind != PixelFormatKind::DepthStencil) {
        return Result<PixelFormat>::Failure(ErrorCode::InvalidArgument);
    }

    return resolved;
}

Result<ResolvedSubresourceRange> ResolveTextureViewRange(TextureDimension dimension,
                                                         TextureUsage usage,
                                                         const TextureSubresources& shape,
                                                         const TextureViewDesc& desc) noexcept {
    const auto invalid = []() noexcept {
        return Result<ResolvedSubresourceRange>::Failure(ErrorCode::InvalidArgument);
    };
    if (desc.access != ViewAccess::Read && desc.access != ViewAccess::ReadWrite) {
        return invalid();
    }

    // 개수 0은 끝까지다. 시작이 밖이거나 끝이 넘치면 거부한다(잘라 받지 않는다).
    if (desc.firstMip >= shape.mipLevels || desc.firstSlice >= shape.slices) {
        return invalid();
    }

    ResolvedSubresourceRange range;
    range.firstMip = desc.firstMip;
    range.mipCount = desc.mipCount != 0 ? desc.mipCount : shape.mipLevels - desc.firstMip;
    range.firstSlice = desc.firstSlice;
    range.sliceCount = desc.sliceCount != 0 ? desc.sliceCount : shape.slices - desc.firstSlice;
    if (range.mipCount > shape.mipLevels - range.firstMip ||
        range.sliceCount > shape.slices - range.firstSlice) {
        return invalid();
    }

    // view 차원 조합(UE RHIResources.cpp:298–300과 같다): 3D는 3D끼리, cube 계열 view는 cube 계열
    // 텍스처만, 쓰기 view는 cube 차원이 없다(D3D·Vulkan에 cube UAV가 없다).
    const bool write = desc.access == ViewAccess::ReadWrite;
    if (static_cast<uint8>(desc.dimension) > static_cast<uint8>(TextureViewDimension::Texture3D)) {
        return invalid();
    }

    const TextureDimension view = TextureViewDimensionOf(dimension, desc);
    const bool texture3D = dimension == TextureDimension::Texture3D;
    if (texture3D != (view == TextureDimension::Texture3D) ||
        (IsCubeDimension(view) && (!IsCubeDimension(dimension) || write))) {
        return invalid();
    }

    // view 차원의 slice 규칙: 3D는 전체, 2D는 첫 slice 하나, cube는 첫 cube 6면(D3D TEXTURE2D·
    // TEXTURECUBE view에 시작 필드가 없다), cube 배열은 6의 배수로 시작·개수.
    const bool wholeSlices = range.firstSlice == 0 && range.sliceCount == shape.slices;
    const bool sliceRule =
        view == TextureDimension::Texture3D   ? wholeSlices
        : view == TextureDimension::Texture2D ? range.firstSlice == 0 && range.sliceCount == 1
        : view == TextureDimension::TextureCube
            ? range.firstSlice == 0 && range.sliceCount == CubeFaceCount
        : view == TextureDimension::TextureCubeArray
            ? range.firstSlice % CubeFaceCount == 0 && range.sliceCount % CubeFaceCount == 0
            : true;
    if (!sliceRule) {
        return invalid();
    }

    // 스텐실 plane(1) view는 cube 차원이 없다(D3D TEXTURECUBE view에 PlaneSlice가 없다, 텍스처 GX2
    // 나머지 C부). cube 텍스처의 스텐실은 2D 배열 view로 읽는다.
    if (desc.plane != 0 && IsCubeDimension(view)) {
        return invalid();
    }

    if (write && (!HasTextureUsage(usage, TextureUsage::Storage) || range.mipCount != 1 ||
                  desc.plane != 0 || !desc.swizzle.IsIdentity())) {
        return invalid();
    }

    return Result<ResolvedSubresourceRange>::Success(range);
}

TransientHeapKind TransientHeapKindOf(const TextureDesc& desc) noexcept {
    return HasTextureUsage(desc.usage, TextureUsage::RenderTarget | TextureUsage::DepthStencil)
               ? TransientHeapKind::Targets
               : TransientHeapKind::Textures;
}

bool IsAttachmentInRange(TextureDimension dimension, uint32 depth, uint32 mipLevels, uint32 slices,
                         uint32 mipLevel, uint32 slice) noexcept {
    if (mipLevel >= mipLevels) {
        return false;
    }

    const uint32 limit =
        dimension == TextureDimension::Texture3D ? MipExtent(depth, mipLevel) : slices;
    return slice < limit;
}

ResolvedSubresourceRange AttachmentSubresource(TextureDimension dimension, uint32 mipLevel,
                                               uint32 slice) noexcept {
    // 3D는 mip 하나가 subresource 하나다(깊이 면은 subresource가 아니다).
    return {mipLevel, 1, dimension == TextureDimension::Texture3D ? 0u : slice, 1};
}

ClearColor ResolveClearColor(PixelFormat format, const ClearColor& color) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(format);
    const bool isSigned = info.shaderType == PixelShaderType::Int;
    if (!isSigned && info.shaderType != PixelShaderType::Uint) {
        return color;
    }

    uint32 channels = 0;
    for (uint32 bits = info.channels; bits != 0; bits >>= 1) {
        channels += bits & 1u;
    }

    constexpr uint32 BitsPerByte = 8;
    // float의 유효 자릿수다. 이보다 넓은 범위의 위 끝은 그 자릿수로 버린 값이다.
    constexpr uint32 FloatPrecisionBits = 24;
    const uint32 channelBits = info.blockBytes * BitsPerByte / channels;
    const uint32 bits = isSigned ? channelBits - 1 : channelBits;
    const uint64 end = uint64{1} << bits;
    const uint64 step =
        bits > FloatPrecisionBits ? uint64{1} << (bits - FloatPrecisionBits) : uint64{1};
    const float maximum = static_cast<float>(end - step);
    const float minimum = isSigned ? -static_cast<float>(end) : 0.0f;
    const auto resolve = [minimum, maximum](float value) noexcept {
        if (math::IsNaN(value)) {
            return 0.0f;
        }

        return static_cast<float>(static_cast<int64>(math::Clamp(value, minimum, maximum)));
    };
    return {resolve(color.r), resolve(color.g), resolve(color.b), resolve(color.a)};
}

TextureDimension TextureViewDimensionOf(TextureDimension texture,
                                        const TextureViewDesc& desc) noexcept {
    switch (desc.dimension) {
    case TextureViewDimension::Same:
        break;
    case TextureViewDimension::Texture2D:
        return TextureDimension::Texture2D;
    case TextureViewDimension::Texture2DArray:
        return TextureDimension::Texture2DArray;
    case TextureViewDimension::TextureCube:
        return TextureDimension::TextureCube;
    case TextureViewDimension::TextureCubeArray:
        return TextureDimension::TextureCubeArray;
    case TextureViewDimension::Texture3D:
        return TextureDimension::Texture3D;
    }

    // cube 계열의 쓰기 view는 면 단위 2D 배열이다(텍스처 GX2 나머지 A부).
    if (desc.access == ViewAccess::ReadWrite && IsCubeDimension(texture)) {
        return TextureDimension::Texture2DArray;
    }

    return texture;
}

uint32 TextureViewBaseMip(const DeviceFeatures& features, const TextureViewDesc& desc) noexcept {
    return features.textureViewRanges ? 0u : desc.firstMip;
}

uint32 TextureViewBaseSlice(const DeviceFeatures& features, const TextureViewDesc& desc) noexcept {
    const bool layeredWrite = desc.access == ViewAccess::ReadWrite && desc.sliceCount != 1;
    return !features.textureViewRanges && layeredWrite ? desc.firstSlice : 0u;
}

PixelFormatCaps RequiredPixelFormatCaps(const TextureDesc& desc) noexcept {
    // 용도 비트마다의 능력을 더한다(RenderTarget | Storage는 둘의 합).
    PixelFormatCaps caps = PixelFormatCaps::None;
    if (HasTextureUsage(desc.usage, TextureUsage::Sampled | TextureUsage::CopyDestination)) {
        caps = caps | PixelFormatCaps::Sampled;
    }

    if (HasTextureUsage(desc.usage, TextureUsage::RenderTarget)) {
        caps = caps | PixelFormatCaps::RenderTarget | PixelFormatCaps::Sampled;
    }

    if (HasTextureUsage(desc.usage, TextureUsage::DepthStencil)) {
        caps = caps | PixelFormatCaps::DepthStencil;
    }

    if (HasTextureUsage(desc.usage, TextureUsage::Storage)) {
        caps = caps | PixelFormatCaps::Sampled | PixelFormatCaps::StorageWrite;
    }

    // mip 사슬은 Mipmaps가 필요하다(Sampled·Storage, 텍스처 GX2 C부의 렌더 타깃·깊이).
    if (desc.mipLevels > 1) {
        caps = caps | PixelFormatCaps::Mipmaps;
    }

    if (desc.sampleCount > 1) {
        caps = caps | PixelFormatCaps::Multisample;
    }

    if (desc.dimension == TextureDimension::Texture3D) {
        caps = caps | PixelFormatCaps::Texture3D;
    } else if (IsCubeDimension(desc.dimension)) {
        caps = caps | PixelFormatCaps::TextureCube;
    }

    return caps;
}

uint32 TextureSliceCount(const TextureDesc& desc) noexcept {
    switch (desc.dimension) {
    case TextureDimension::Texture2D:
    case TextureDimension::Texture3D:
        return 1;
    case TextureDimension::Texture2DArray:
        return desc.arraySize;
    case TextureDimension::TextureCube:
        return CubeFaceCount;
    case TextureDimension::TextureCubeArray:
        // 층 수 상한(장치 한도 2048)을 크게 넘는 값도 넘치지 않게 64-bit로 셈한 뒤 자른다.
        return uint64{desc.arraySize} * CubeFaceCount > NumericLimits<uint32>::Max()
                   ? NumericLimits<uint32>::Max()
                   : desc.arraySize * CubeFaceCount;
    }

    return 0;
}

uint32 TextureFullMipCount(const TextureDesc& desc) noexcept {
    const uint32 planar = FullMipCount(desc.width, desc.height);
    if (desc.dimension != TextureDimension::Texture3D) {
        return planar;
    }

    const uint32 deep = FullMipCount(desc.depth, 1);
    return deep > planar ? deep : planar;
}

uint32 TextureMipImageCount(const TextureDesc& desc, uint32 level) noexcept {
    if (desc.dimension == TextureDimension::Texture3D) {
        return MipExtent(desc.depth, level);
    }

    return TextureSliceCount(desc);
}

uint64 TextureMipBytes(const TextureDesc& desc, uint32 level) noexcept {
    const uint64 image = PixelFormatImageBytes(desc.format, MipExtent(desc.width, level),
                                               MipExtent(desc.height, level));
    uint64 bytes = 0;
    return TryMultiply(image, uint64{TextureMipImageCount(desc, level)}, bytes) ? bytes : 0u;
}

uint64 TextureMipPlaneBytes(const TextureDesc& desc, uint32 level, uint32 plane) noexcept {
    if (plane >= PixelFormatPlaneCount(desc.format)) {
        return 0;
    }

    const uint64 image = PixelFormatPlaneImageBytes(
        desc.format, plane, MipExtent(desc.width, level), MipExtent(desc.height, level));
    uint64 bytes = 0;
    return TryMultiply(image, uint64{TextureMipImageCount(desc, level)}, bytes) ? bytes : 0u;
}

uint64 TextureDataBytes(const TextureDesc& desc) noexcept {
    if (desc.mipLevels == 0 || desc.mipLevels > TextureFullMipCount(desc)) {
        return 0;
    }

    uint64 total = 0;
    for (uint32 level = 0; level < desc.mipLevels; ++level) {
        const uint64 bytes = TextureMipBytes(desc, level);
        if (bytes == 0 || !TryAdd(total, bytes, total)) {
            return 0;
        }
    }

    return total;
}

namespace {

// 이미지 한 장 안의 사각형이 복사할 수 있는 자리인지 보고 블록 배치를 낸다(원본 메모리는 보지
// 않는다).
Result<TextureRegionLayout> RegionBlocks(const TextureDesc& desc, uint32 mipLevel,
                                         const TextureRegion2D& region) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(desc.format);
    // 색·블록 압축 형식만이다(깊이 형식은 깊이 타깃이고 비디오는 다중 plane이다).
    const bool colorLike =
        info.kind == PixelFormatKind::Color || info.kind == PixelFormatKind::Compressed;
    const bool supported = desc.sampleCount == 1 && colorLike && info.planeCount == 1 &&
                           info.blockBytes != 0 && info.blockWidth != 0 && info.blockHeight != 0;
    if (!supported || mipLevel >= desc.mipLevels || region.width == 0 || region.height == 0 ||
        region.layer >= TextureMipImageCount(desc, mipLevel)) {
        return Result<TextureRegionLayout>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 mipWidth = MipExtent(desc.width, mipLevel);
    const uint32 mipHeight = MipExtent(desc.height, mipLevel);
    if (region.x >= mipWidth || region.width > mipWidth - region.x || region.y >= mipHeight ||
        region.height > mipHeight - region.y) {
        return Result<TextureRegionLayout>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 blockWidth = info.blockWidth;
    const uint32 blockHeight = info.blockHeight;
    const bool widthFits = region.width % blockWidth == 0 || region.x + region.width == mipWidth;
    const bool heightFits =
        region.height % blockHeight == 0 || region.y + region.height == mipHeight;
    if (region.x % blockWidth != 0 || region.y % blockHeight != 0 || !widthFits || !heightFits) {
        return Result<TextureRegionLayout>::Failure(ErrorCode::InvalidArgument);
    }

    TextureRegionLayout layout;
    layout.blockX = region.x / blockWidth;
    layout.blockY = region.y / blockHeight;
    layout.blockColumns = (region.width + blockWidth - 1) / blockWidth;
    layout.blockRows = (region.height + blockHeight - 1) / blockHeight;
    layout.blockBytes = info.blockBytes;
    layout.rowBytes = uint64{layout.blockColumns} * info.blockBytes;
    return Result<TextureRegionLayout>::Success(layout);
}

// 텍스처 사이 복사의 한쪽 사각형이다(위치는 음수가 아니다).
TextureRegion2D CopySide(const IntVec2& offset, uint32 width, uint32 height,
                         uint32 slice) noexcept {
    return {static_cast<uint32>(offset.x), static_cast<uint32>(offset.y), width, height, slice};
}

} // namespace

Result<TextureRegionLayout> CheckTextureRegion(const TextureDesc& desc, uint32 mipLevel,
                                               const TextureRegion2D& region, uint64 sourceRowPitch,
                                               uint64 pixelBytes) noexcept {
    auto blocks = RegionBlocks(desc, mipLevel, region);
    if (!blocks) {
        return blocks;
    }

    const TextureRegionLayout& layout = blocks.Value();
    uint64 needed = 0;
    if (sourceRowPitch < layout.rowBytes ||
        !TryMultiply(sourceRowPitch, uint64{layout.blockRows - 1}, needed) ||
        !TryAdd(needed, layout.rowBytes, needed) || pixelBytes < needed) {
        return Result<TextureRegionLayout>::Failure(ErrorCode::InvalidArgument);
    }

    return blocks;
}

bool IsBlockReinterpretCopy(PixelFormat destination, PixelFormat source) noexcept {
    const PixelFormatInfo& block = GetPixelFormatInfo(destination);
    const bool integerTexel = source == PixelFormat::RG32Uint ||
                              source == PixelFormat::RGBA16Uint ||
                              source == PixelFormat::RGBA32Uint;
    return integerTexel && block.kind == PixelFormatKind::Compressed &&
           block.blockBytes == GetPixelFormatInfo(source).blockBytes;
}

Result<TextureCopyLayout> CheckTextureCopyRegion(const DeviceCaps& caps,
                                                 const TextureDesc& destination,
                                                 const TextureDesc& source,
                                                 const TextureCopyRegion& region) noexcept {
    const bool reinterprets = IsBlockReinterpretCopy(destination.format, source.format);
    const PixelFormatInfo& target = GetPixelFormatInfo(destination.format);
    const bool sameLayout =
        destination.format == source.format ||
        (target.srgbPair != PixelFormat::Unknown && target.srgbPair == source.format);
    const bool volume = destination.dimension == TextureDimension::Texture3D ||
                        source.dimension == TextureDimension::Texture3D;
    if (volume || (!sameLayout && !reinterprets) || region.size.x <= 0 || region.size.y <= 0 ||
        region.sourceOffset.x < 0 || region.sourceOffset.y < 0 || region.destinationOffset.x < 0 ||
        region.destinationOffset.y < 0) {
        return Result<TextureCopyLayout>::Failure(ErrorCode::InvalidArgument);
    }

    const auto width = static_cast<uint32>(region.size.x);
    const auto height = static_cast<uint32>(region.size.y);
    auto from = RegionBlocks(source, region.sourceMip,
                             CopySide(region.sourceOffset, width, height, region.sourceSlice));
    if (!from) {
        return Result<TextureCopyLayout>::Failure(from.Error());
    }

    // 원본 사각형이 mip 안이므로 곱은 넘치지 않는다.
    TextureCopyLayout layout;
    layout.blockColumns = from.Value().blockColumns;
    layout.blockRows = from.Value().blockRows;
    layout.blockBytes = from.Value().blockBytes;
    layout.destinationWidth = reinterprets ? width * target.blockWidth : width;
    layout.destinationHeight = reinterprets ? height * target.blockHeight : height;
    layout.reinterprets = reinterprets;
    auto to = RegionBlocks(destination, region.destinationMip,
                           CopySide(region.destinationOffset, layout.destinationWidth,
                                    layout.destinationHeight, region.destinationSlice));
    if (!to) {
        return Result<TextureCopyLayout>::Failure(to.Error());
    }

    if (reinterprets && !caps.features.textureRegionCopyReinterpret) {
        return Result<TextureCopyLayout>::Failure(ErrorCode::Unsupported);
    }

    return Result<TextureCopyLayout>::Success(layout);
}

bool TextureStartsEmpty(const TextureDesc& desc) noexcept {
    return desc.deferredContents || !TakesInitialPixels(desc.usage);
}

Result<void> CheckTextureMipCopy(const TextureDesc& destination, uint32 destinationMip,
                                 const TextureDesc& source, uint32 sourceMip,
                                 uint32 mipCount) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(source.format);
    const bool colorLike =
        (info.kind == PixelFormatKind::Color || info.kind == PixelFormatKind::Compressed) &&
        info.planeCount == 1;
    const bool sameShape = destination.dimension == source.dimension &&
                           destination.format == source.format &&
                           TextureSliceCount(destination) == TextureSliceCount(source);
    const TextureUsage attachment = TextureUsage::RenderTarget | TextureUsage::DepthStencil;
    if (!colorLike || !sameShape || destination.sampleCount != 1 || source.sampleCount != 1 ||
        HasTextureUsage(destination.usage, attachment) ||
        HasTextureUsage(source.usage, attachment)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 뺄셈으로 비교해 첫 mip + 수의 uint32 넘침을 피한다.
    if (mipCount == 0 || destinationMip >= destination.mipLevels ||
        mipCount > destination.mipLevels - destinationMip || sourceMip >= source.mipLevels ||
        mipCount > source.mipLevels - sourceMip) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool volume = source.dimension == TextureDimension::Texture3D;
    for (uint32 index = 0; index < mipCount; ++index) {
        const uint32 to = destinationMip + index;
        const uint32 from = sourceMip + index;
        if (MipExtent(destination.width, to) != MipExtent(source.width, from) ||
            MipExtent(destination.height, to) != MipExtent(source.height, from) ||
            (volume && MipExtent(destination.depth, to) != MipExtent(source.depth, from))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

void CopyTextureRegionRows(const TextureRegionLayout& layout, const uint8* source,
                           uint64 sourceRowPitch, uint8* destination,
                           uint64 destinationRowPitch) noexcept {
    for (uint32 row = 0; row < layout.blockRows; ++row) {
        platform::MemoryCopy(destination + row * destinationRowPitch, source + row * sourceRowPitch,
                             static_cast<usize>(layout.rowBytes));
    }
}

bool IsValidSampleCount(uint32 sampleCount) noexcept {
    return sampleCount != 0 && sampleCount <= MaxSampleCount &&
           (sampleCount & (sampleCount - 1)) == 0;
}

Result<void> ValidateTextureDesc(const TextureDesc& desc) noexcept {
    if (!IsValidTextureDimension(desc.dimension) || !IsValidTextureUsage(desc.usage) ||
        !IsValidPixelFormat(desc.format) || desc.width == 0 || desc.height == 0 ||
        desc.depth == 0 || desc.arraySize == 0 || !IsValidSamplerDesc(desc.sampler) ||
        !IsValidChannelSwizzle(desc.swizzle)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if ((desc.dimension != TextureDimension::Texture3D && desc.depth != 1) ||
        (!IsArrayDimension(desc.dimension) && desc.arraySize != 1) ||
        (IsCubeDimension(desc.dimension) && desc.width != desc.height)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool attachment =
        HasTextureUsage(desc.usage, TextureUsage::RenderTarget | TextureUsage::DepthStencil);
    const bool storage = HasTextureUsage(desc.usage, TextureUsage::Storage);
    const bool depthTarget = HasTextureUsage(desc.usage, TextureUsage::DepthStencil);
    if (desc.mipLevels == 0 || desc.mipLevels > TextureFullMipCount(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 3D 깊이 attachment는 없다(D3D에 3D DSV가 없다).
    if (depthTarget && desc.dimension == TextureDimension::Texture3D) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PixelFormatInfo& info = GetPixelFormatInfo(desc.format);
    const bool depth =
        info.kind == PixelFormatKind::Depth || info.kind == PixelFormatKind::DepthStencil;
    if ((depthTarget || desc.sampler.comparison) && !depth) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (storage && (depth || info.planeCount > 1)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.usage == TextureUsage::CopyDestination && info.kind != PixelFormatKind::Color &&
        info.kind != PixelFormatKind::Compressed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // MSAA는 렌더 타깃·깊이의 2D·2D 배열, mip 1만이다(초기 픽셀·UAV·mip 사슬이 없다. cube·3D MSAA는
    // D3D·Vulkan에 없다, 텍스처 GX2 나머지 C부).
    const bool msaaDimension = desc.dimension == TextureDimension::Texture2D ||
                               desc.dimension == TextureDimension::Texture2DArray;
    if (!IsValidSampleCount(desc.sampleCount) ||
        (desc.sampleCount > 1 &&
         (!attachment || storage || !msaaDimension || desc.mipLevels != 1))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 다중 plane 깊이(D24S8·D32S8)는 깊이 attachment면 2D 배열·cube·cube 배열도 받는다(텍스처 GX2
    // 나머지 C부, 3D 깊이는 위에서 거부). 초기 픽셀이 있는 다중 plane 깊이와 비디오 형식의 2D 밖
    // 차원은 용도가 없어 Unsupported다.
    if (desc.dimension != TextureDimension::Texture2D && info.planeCount > 1 &&
        !(depth && depthTarget)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<void> CheckTextureLimits(const DeviceCaps& caps, const TextureDesc& desc) noexcept {
    const DeviceLimits& limits = caps.limits;
    uint32 side = limits.textureSize2D;
    if (desc.dimension == TextureDimension::Texture3D) {
        side = limits.textureSize3D;
    } else if (IsCubeDimension(desc.dimension)) {
        side = limits.textureSizeCube;
    }

    const bool tooLarge = desc.width > side || desc.height > side ||
                          (desc.dimension == TextureDimension::Texture3D && desc.depth > side);
    const bool tooManySlices = TextureSliceCount(desc) > limits.textureArrayLayers;
    const bool cubeArray =
        desc.dimension == TextureDimension::TextureCubeArray && !caps.features.textureCubeArray;
    if (tooLarge || tooManySlices || cubeArray) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

} // namespace rocks::graphics
