#include <Renderer/RayVertexDeformer.h>

#include <Base/NumericLimits.h>
#include <GraphicsTypes/VertexFormat.h>
#include <RenderData/RenderMeshDesc.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RenderMeshTable.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

static_assert(RayDeformStreamUint4Count == RayDeformRecordUint4Count - RayDeformStreamsUint4,
              "a deform record is its header and the stream slots");

namespace {

using graphics::VertexFormat;

static_assert(RayDeformFormatFloat2 == static_cast<uint32>(VertexFormat::Float2));
static_assert(RayDeformFormatFloat3 == static_cast<uint32>(VertexFormat::Float3));
static_assert(RayDeformFormatFloat4 == static_cast<uint32>(VertexFormat::Float4));
static_assert(RayDeformFormatByte4Snorm == static_cast<uint32>(VertexFormat::Byte4Snorm));
static_assert(RayDeformFormatUByte4 == static_cast<uint32>(VertexFormat::UByte4));
static_assert(RayDeformFormatUByte4Unorm == static_cast<uint32>(VertexFormat::UByte4Unorm));
static_assert(RayDeformFormatBgra8Unorm == static_cast<uint32>(VertexFormat::Bgra8Unorm));
static_assert(RayDeformFormatShort4Snorm == static_cast<uint32>(VertexFormat::Short4Snorm));
static_assert(RayDeformFormatHalf2 == static_cast<uint32>(VertexFormat::Half2));
static_assert(RayDeformFormatHalf4 == static_cast<uint32>(VertexFormat::Half4));
static_assert(RayDeformFormatUShort4 == static_cast<uint32>(VertexFormat::UShort4));
static_assert(RayDeformFormatUShort4Unorm == static_cast<uint32>(VertexFormat::UShort4Unorm));
static_assert(RayDeformLocationCount == MaterialBoneWeightsExtraLocation + 1);

// 셰이더가 푸는 형식인가다(RayVertexDeform.rsf LoadDeformFloats·LoadDeformIntegers).
bool IsRayDeformFormat(VertexFormat format, bool integer) noexcept {
    switch (format) {
    case VertexFormat::UByte4:
    case VertexFormat::UShort4:
        return integer;
    case VertexFormat::Float2:
    case VertexFormat::Float3:
    case VertexFormat::Float4:
    case VertexFormat::Byte4Snorm:
    case VertexFormat::UByte4Unorm:
    case VertexFormat::Bgra8Unorm:
    case VertexFormat::Short4Snorm:
    case VertexFormat::Half2:
    case VertexFormat::Half4:
    case VertexFormat::UShort4Unorm:
        return !integer;
    default:
        return false;
    }
}

} // namespace

bool EncodeRayDeformStreams(const RenderMesh& mesh,
                            shader::ShaderUint4 (&streams)[RayDeformStreamUint4Count]) noexcept {
    const RenderVertexStreamDesc* found[RayDeformLocationCount] = {};
    const RenderVertexStreamDesc* lastTexCoord = nullptr;
    for (const RenderVertexStreamDesc& stream : mesh.streams) {
        if (stream.location >= RayDeformLocationCount) {
            continue;
        }

        const bool integer = stream.location == RenderMeshBoneIndicesLocation ||
                             stream.location == MaterialBoneIndicesExtraLocation;
        if (stream.buffer != mesh.streams[0].buffer || stream.stride % 4 != 0 ||
            stream.stride > RayDeformStrideMask || stream.offset > NumericLimits<uint32>::Max() ||
            !IsRayDeformFormat(stream.format, integer)) {
            return false;
        }

        found[stream.location] = &stream;
        const bool texCoord = stream.location >= MaterialFirstTexCoordLocation &&
                              stream.location <= MaterialLastTexCoordLocation;
        if (texCoord && (lastTexCoord == nullptr || lastTexCoord->location < stream.location)) {
            lastTexCoord = &stream;
        }
    }

    for (uint32 location = MaterialFirstTexCoordLocation; location <= MaterialLastTexCoordLocation;
         ++location) {
        found[location] = found[location] != nullptr ? found[location] : lastTexCoord;
    }

    for (uint32 pair = 0; pair < RayDeformStreamUint4Count; ++pair) {
        uint32 values[4] = {};
        for (uint32 half = 0; half < 2; ++half) {
            if (const RenderVertexStreamDesc* stream = found[pair * 2 + half]; stream != nullptr) {
                values[half * 2] = static_cast<uint32>(stream->offset);
                values[half * 2 + 1] = stream->stride | (static_cast<uint32>(stream->format) << 16);
            }
        }

        streams[pair] = shader::ShaderUint4{values[0], values[1], values[2], values[3]};
    }

    return found[RenderMeshPositionLocation] != nullptr;
}

} // namespace rocks::render
