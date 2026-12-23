#include <IgnisCore/Lightmap/BakedAllocationFile.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeUnitFile.h>

#include "../Backend/BakeFileArchive.h"
#include "../Backend/BakePackedFile.h"

namespace rocks::ignis {

namespace BakedAllocationFile_cpp {

constexpr usize HeaderBytes = 160;
constexpr usize ColorBytes = 4;
constexpr usize Vec4Bytes = 4 * sizeof(float);
constexpr usize QuantizationBytes = (2 * LightmapCoefficientCount + 1) * Vec4Bytes;
constexpr uint32 KnownLayers =
    BakedHighQualityLayer | BakedLowQualityLayer | BakedSkyOcclusionLayer | BakedShadowLayers;
constexpr uint32 LightmapLayerBits =
    BakedHighQualityLayer | BakedLowQualityLayer | BakedSkyOcclusionLayer;

struct Header {
    BakedAllocationKey key;
    uint32 layers = 0;
    uint32 coveredTexels = 0;
    uint32 invalidTexels = 0;
    uint32 relevantCount = 0;
    uint32 irrelevantCount = 0;
    uint64 bodyBytes = 0;
    uint64 packedBytes = 0;
};

usize BodyBytes(usize texels, uint32 layers, usize lightCount) noexcept {
    usize perTexel = layers != 0 ? 1 : 0;
    perTexel +=
        (layers & BakedHighQualityLayer) != 0 ? LightmapCoefficientPairSize * ColorBytes : 0;
    perTexel += (layers & BakedLowQualityLayer) != 0 ? LightmapCoefficientPairSize * ColorBytes : 0;
    perTexel += (layers & BakedSkyOcclusionLayer) != 0 ? ColorBytes : 0;
    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        perTexel += (layers & BakedShadowLayer(channel)) != 0 ? 1 : 0;
    }

    return QuantizationBytes + lightCount * sizeof(uint32) + texels * perTexel;
}

// 라이트맵 층은 HQ가 있을 때만 있다.
bool AreValidLayers(uint32 layers) noexcept {
    return (layers & ~KnownLayers) == 0 &&
           ((layers & LightmapLayerBits) == 0 || (layers & BakedHighQualityLayer) != 0);
}

bool IsValidHeader(const Header& header) noexcept {
    const uint64 texels = uint64{header.key.width} * header.key.height;
    return header.key.width > 0 && header.key.height > 0 &&
           header.key.width <= BakeMaxShadowResolution &&
           header.key.height <= BakeMaxShadowResolution && AreValidLayers(header.layers) &&
           header.coveredTexels <= texels && header.invalidTexels <= header.coveredTexels;
}

void WriteHeader(BakeFileWriter& writer, const Header& header) noexcept {
    writer.Raw(Span<const uint8>(BakedAllocationFileMagic));
    writer.U32(BakedAllocationFileFormatVersion);
    writer.Hash(header.key.sceneRevision);
    writer.U32(header.key.postProcessVersion);
    writer.Hash(header.key.denoiser);
    writer.U32(header.key.allocation);
    writer.U32(header.key.width);
    writer.U32(header.key.height);
    writer.Hash(header.key.units);
    writer.U32(header.layers);
    writer.U32(header.coveredTexels);
    writer.U32(header.invalidTexels);
    writer.U32(header.relevantCount);
    writer.U32(header.irrelevantCount);
    writer.U32(0);
    writer.U64(header.bodyBytes);
    writer.U64(header.packedBytes);
}

Result<Header> ReadHeader(Span<const uint8> bytes) noexcept {
    BakeFileReader reader(bytes);
    const Span<const uint8> magic = reader.Raw(sizeof(BakedAllocationFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() || platform::MemoryCompare(magic.Data(), BakedAllocationFileMagic,
                                                   sizeof(BakedAllocationFileMagic)) != 0) {
        return Result<Header>::Failure(ErrorCode::CorruptData);
    }

    if (version != BakedAllocationFileFormatVersion) {
        return Result<Header>::Failure(ErrorCode::Unsupported);
    }

    Header out;
    out.key.sceneRevision = reader.Hash();
    out.key.postProcessVersion = reader.U32();
    out.key.denoiser = reader.Hash();
    out.key.allocation = reader.U32();
    out.key.width = reader.U32();
    out.key.height = reader.U32();
    out.key.units = reader.Hash();
    out.layers = reader.U32();
    out.coveredTexels = reader.U32();
    out.invalidTexels = reader.U32();
    out.relevantCount = reader.U32();
    out.irrelevantCount = reader.U32();
    const uint32 reserved = reader.U32();
    out.bodyBytes = reader.U64();
    out.packedBytes = reader.U64();
    return reader.Failed() || reserved != 0 || !IsValidHeader(out)
               ? Result<Header>::Failure(ErrorCode::CorruptData)
               : Result<Header>::Success(out);
}

// 층의 배열과 있어야 할 크기를 action(배열, byte 수)에 파일 순서로 준다. 거짓을 돌려주면 멈춘다.
template <class Baked, class Action>
bool ForEachLayer(Baked& baked, const Action& action) noexcept {
    const usize texels = baked.TexelCount();
    const auto sizeOf = [&](uint32 layer, usize texelBytes) noexcept {
        return (baked.layers & layer) != 0 ? texels * texelBytes : 0;
    };
    if (!action(baked.coverage, baked.layers != 0 ? texels : 0)) {
        return false;
    }

    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        const uint32 layer =
            index < LightmapLqCoefficientIndex ? BakedHighQualityLayer : BakedLowQualityLayer;
        if (!action(baked.coefficients[index], sizeOf(layer, ColorBytes))) {
            return false;
        }
    }

    if (!action(baked.skyOcclusion, sizeOf(BakedSkyOcclusionLayer, ColorBytes))) {
        return false;
    }

    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        if (!action(baked.shadows[channel], sizeOf(BakedShadowLayer(channel), 1))) {
            return false;
        }
    }

    return true;
}

bool AreLightsSorted(Span<const uint32> lights) noexcept {
    for (usize index = 1; index < lights.Size(); ++index) {
        if (lights[index] <= lights[index - 1]) {
            return false;
        }
    }

    return true;
}

// 덮음 bit는 있는 층에만 있다. 폭은 쓰는 채널에만 있다.
bool HasValidValues(const BakedAllocation& baked) noexcept {
    const uint32 known = (baked.layers & BakedShadowLayers) |
                         ((baked.layers & BakedHighQualityLayer) != 0 ? BakedLightmapCoverage : 0u);
    for (const uint8 bits : baked.coverage) {
        if ((bits & ~known) != 0) {
            return false;
        }
    }

    const Vec4& inverse = baked.invUniformPenumbraSize;
    const float widths[StaticShadowChannelCount] = {inverse.x, inverse.y, inverse.z, inverse.w};
    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        const bool isUsed = (baked.layers & BakedShadowLayer(channel)) != 0;
        const bool isValid = isUsed ? math::IsFinite(widths[channel]) && widths[channel] >= 1.0f
                                    : widths[channel] == 0.0f;
        if (!isValid) {
            return false;
        }
    }

    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        if (!baked.quantization.scaleVectors[index].IsFinite() ||
            !baked.quantization.addVectors[index].IsFinite()) {
            return false;
        }
    }

    return AreLightsSorted(baked.relevantStaticLights.View()) &&
           AreLightsSorted(baked.irrelevantLights.View());
}

void WriteVec4(BakeFileWriter& writer, const Vec4& value) noexcept {
    writer.F32(value.x);
    writer.F32(value.y);
    writer.F32(value.z);
    writer.F32(value.w);
}

Vec4 ReadVec4(BakeFileReader& reader) noexcept {
    const float x = reader.F32();
    const float y = reader.F32();
    const float z = reader.F32();
    const float w = reader.F32();
    return Vec4(x, y, z, w);
}

ErrorCode ReadLights(BakeFileReader& reader, uint32 count, uint32 lightCount,
                     Array<uint32>& out) noexcept {
    if (!out.TryResize(count)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32& light : out) {
        light = reader.U32();
        if (light >= lightCount) {
            return ErrorCode::CorruptData;
        }
    }

    return ErrorCode::None;
}

ErrorCode ReadBody(BakeFileReader& reader, const Header& header, uint32 lightCount,
                   BakedAllocation& out) noexcept {
    for (Vec4& scale : out.quantization.scaleVectors) {
        scale = ReadVec4(reader);
    }

    for (Vec4& add : out.quantization.addVectors) {
        add = ReadVec4(reader);
    }

    out.invUniformPenumbraSize = ReadVec4(reader);
    if (const ErrorCode error =
            ReadLights(reader, header.relevantCount, lightCount, out.relevantStaticLights);
        error != ErrorCode::None) {
        return error;
    }

    if (const ErrorCode error =
            ReadLights(reader, header.irrelevantCount, lightCount, out.irrelevantLights);
        error != ErrorCode::None) {
        return error;
    }

    const bool isRead = ForEachLayer(out, [&](Array<uint8>& layer, usize bytes) noexcept {
        return layer.TryAppend(reader.Raw(bytes));
    });
    if (!isRead) {
        return ErrorCode::OutOfMemory;
    }

    return reader.AtEnd() && HasValidValues(out) ? ErrorCode::None : ErrorCode::CorruptData;
}

} // namespace BakedAllocationFile_cpp

Result<ContentHash> WriteBakedAllocationFile(const BakedAllocation& baked,
                                             Array<uint8>& out) noexcept {
    using namespace BakedAllocationFile_cpp;
    static_assert(BakedAllocationFileMinBytes == HeaderBytes + ContentHash::Bytes);
    Header header;
    header.key = baked.key;
    header.layers = baked.layers;
    header.coveredTexels = baked.coveredTexels;
    header.invalidTexels = baked.invalidTexels;
    header.relevantCount = static_cast<uint32>(baked.relevantStaticLights.Size());
    header.irrelevantCount = static_cast<uint32>(baked.irrelevantLights.Size());
    const bool hasSizes = IsValidHeader(header) &&
                          ForEachLayer(baked, [](const Array<uint8>& layer, usize bytes) noexcept {
                              return layer.Size() == bytes;
                          });
    if (!hasSizes || !HasValidValues(baked)) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    BakeFileWriter body(allocator);
    if (auto reserved = body.Reserve(
            BodyBytes(baked.TexelCount(), baked.layers,
                      baked.relevantStaticLights.Size() + baked.irrelevantLights.Size()));
        !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    for (const Vec4& scale : baked.quantization.scaleVectors) {
        WriteVec4(body, scale);
    }

    for (const Vec4& add : baked.quantization.addVectors) {
        WriteVec4(body, add);
    }

    WriteVec4(body, baked.invUniformPenumbraSize);
    for (const uint32 light : baked.relevantStaticLights) {
        body.U32(light);
    }

    for (const uint32 light : baked.irrelevantLights) {
        body.U32(light);
    }

    (void)ForEachLayer(baked, [&](const Array<uint8>& layer, usize) noexcept {
        body.Raw(layer.View());
        return true;
    });
    if (body.Error() != ErrorCode::None) {
        return Result<ContentHash>::Failure(body.Error());
    }

    auto packed = PackBakeBody(body.View(), allocator);
    if (!packed) {
        return Result<ContentHash>::Failure(packed.Error());
    }

    header.bodyBytes = body.View().Size();
    header.packedBytes = packed.Value().Size();
    BakeFileWriter file(allocator);
    if (auto reserved = file.Reserve(HeaderBytes + packed.Value().Size() + ContentHash::Bytes);
        !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    WriteHeader(file, header);
    const ContentHash hash = HashBakePackedFile(file.View(), body.View());
    file.Raw(packed.Value().View());
    file.Hash(hash);
    if (file.Error() != ErrorCode::None) {
        return Result<ContentHash>::Failure(file.Error());
    }

    out = file.TakeBytes();
    return Result<ContentHash>::Success(hash);
}

uint64 MaxBakedAllocationFileBytes(uint32 width, uint32 height, uint32 lightCount) noexcept {
    using namespace BakedAllocationFile_cpp;
    // 광원 하나는 두 목록 가운데 하나에만 있다.
    return MaxBakePackedFileBytes(
        HeaderBytes, BodyBytes(static_cast<usize>(width) * height, KnownLayers, lightCount));
}

Result<BakedAllocationKey> ReadBakedAllocationKey(Span<const uint8> bytes) noexcept {
    auto header = BakedAllocationFile_cpp::ReadHeader(bytes);
    return header ? Result<BakedAllocationKey>::Success(header.Value().key)
                  : Result<BakedAllocationKey>::Failure(header.Error());
}

Result<BakedAllocationFile> ReadBakedAllocationFile(Span<const uint8> bytes, uint32 lightCount,
                                                    Allocator& allocator) noexcept {
    using namespace BakedAllocationFile_cpp;
    auto read = ReadHeader(bytes);
    if (!read) {
        return Result<BakedAllocationFile>::Failure(read.Error());
    }

    const Header& header = read.Value();
    const usize texels = static_cast<usize>(header.key.width) * header.key.height;
    if (header.relevantCount > lightCount || header.irrelevantCount > lightCount ||
        header.bodyBytes !=
            BodyBytes(texels, header.layers,
                      static_cast<usize>(header.relevantCount) + header.irrelevantCount)) {
        return Result<BakedAllocationFile>::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> body(allocator);
    auto hash = UnpackBakeFile(bytes, HeaderBytes, header.packedBytes, header.bodyBytes,
                               header.bodyBytes, body);
    if (!hash) {
        return Result<BakedAllocationFile>::Failure(hash.Error());
    }

    BakedAllocationFile out(allocator);
    out.hash = hash.Value();
    out.baked.key = header.key;
    out.baked.layers = header.layers;
    out.baked.coveredTexels = header.coveredTexels;
    out.baked.invalidTexels = header.invalidTexels;
    BakeFileReader reader(body.View());
    const ErrorCode error = ReadBody(reader, header, lightCount, out.baked);
    return error == ErrorCode::None
               ? Result<BakedAllocationFile>::Success(static_cast<BakedAllocationFile&&>(out))
               : Result<BakedAllocationFile>::Failure(error);
}

} // namespace rocks::ignis
