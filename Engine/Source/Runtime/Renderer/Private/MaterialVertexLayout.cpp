#include <Renderer/MaterialVertexLayout.h>

#include <Renderer/RenderMeshTable.h>

namespace rocks::render {

const char* MaterialLayoutResultName(MaterialLayoutResult result) noexcept {
    switch (result) {
    case MaterialLayoutResult::Ready:
        return "ready";
    case MaterialLayoutResult::MissingTangentBasis:
        return "the mesh has no tangent or normal stream";
    case MaterialLayoutResult::MissingVertexCount:
        return "the mesh has no color or UV stream and no vertex count for the default stream";
    case MaterialLayoutResult::Unsupported:
        return "the vertex layout exceeds the stream limit or reads an unknown location";
    }

    return "unknown";
}

MaterialLayoutResult BuildMaterialVertexLayout(const RenderMesh& mesh, uint32 attributeMask,
                                               MaterialVertexLayout& out,
                                               uint32 lightmapTexCoordPair) noexcept {
    if ((attributeMask >> MaterialLocationCount) != 0) {
        return MaterialLayoutResult::Unsupported;
    }

    const auto find = [&mesh](uint32 location) noexcept -> int64 {
        for (usize index = 0; index < mesh.streams.Size(); ++index) {
            if (mesh.streams[index].location == location) {
                return static_cast<int64>(index);
            }
        }

        return -1;
    };

    // 셰이더가 메시보다 많은 UV 쌍을 읽으면 마지막 UV stream을 되풀이한다(21.5절).
    int64 lastTexCoord = -1;
    for (uint32 location = MaterialFirstTexCoordLocation; location <= MaterialLastTexCoordLocation;
         ++location) {
        if (const int64 found = find(location); found >= 0) {
            lastTexCoord = found;
        }
    }

    // 메시 stream source의 장치 stream과 그 안 offset이다(같은 버퍼·stride이고 이미 있는 stream의
    // offset 뒤 한 정점 안이면 그 stream에 묶는다 — interleave, 38.5a절 RS12a).
    const auto streamFor = [&out, &mesh](uint32 source, uint32 stride,
                                         uint32& attributeOffset) noexcept -> int64 {
        attributeOffset = 0;
        for (uint32 index = 0; index < out.streamCount; ++index) {
            if (out.sources[index] == source) {
                return index;
            }

            if (source != DefaultStreamSource && out.sources[index] != DefaultStreamSource) {
                const RenderVertexStreamDesc& base = mesh.streams[out.sources[index]];
                const RenderVertexStreamDesc& stream = mesh.streams[source];
                if (base.buffer.slot.index == stream.buffer.slot.index &&
                    base.buffer.slot.generation == stream.buffer.slot.generation &&
                    base.stride == stream.stride && stream.offset > base.offset &&
                    stream.offset - base.offset < base.stride) {
                    attributeOffset = static_cast<uint32>(stream.offset - base.offset);
                    return index;
                }
            }
        }

        if (out.streamCount == graphics::MaxVertexStreams) {
            return -1;
        }

        out.sources[out.streamCount] = source;
        out.streams[out.streamCount].stride = stride;
        return out.streamCount++;
    };

    for (uint32 location = 0; location < MaterialLocationCount; ++location) {
        if ((attributeMask & (1u << location)) == 0) {
            continue;
        }

        const bool lightmapTexCoord = location == MaterialLightmapTexCoordLocation;
        const bool texCoord = lightmapTexCoord || (location >= MaterialFirstTexCoordLocation &&
                                                   location <= MaterialLastTexCoordLocation);
        // 라이트맵 UV는 그 채널이 든 UV 쌍의 stream이다(30.6.4절 RS7e1).
        int64 source = find(lightmapTexCoord ? MaterialFirstTexCoordLocation + lightmapTexCoordPair
                                             : location);
        if (source < 0 && texCoord) {
            source = lastTexCoord;
        }

        graphics::VertexAttribute attribute;
        attribute.location = location;
        const bool extraInfluence = location == MaterialBoneIndicesExtraLocation ||
                                    location == MaterialBoneWeightsExtraLocation;
        if (source >= 0) {
            const RenderVertexStreamDesc& stream = mesh.streams[static_cast<usize>(source)];
            uint32 attributeOffset = 0;
            const int64 index =
                streamFor(static_cast<uint32>(source), stream.stride, attributeOffset);
            if (index < 0) {
                return MaterialLayoutResult::Unsupported;
            }

            attribute.format = stream.format;
            attribute.offset = attributeOffset;
            attribute.stream = static_cast<uint32>(index);
        } else if (location == MaterialColorLocation || texCoord || extraInfluence) {
            if (mesh.vertexCount == 0) {
                return MaterialLayoutResult::MissingVertexCount;
            }

            uint32 unused = 0;
            const int64 index = streamFor(DefaultStreamSource, DefaultStreamStride, unused);
            if (index < 0) {
                return MaterialLayoutResult::Unsupported;
            }

            const bool color = location == MaterialColorLocation;
            if (extraInfluence) {
                // 영향 4개 메시의 둘째 벌은 0 번호·0 가중이다(38.5a절 RS12a).
                const bool indices = location == MaterialBoneIndicesExtraLocation;
                attribute.format =
                    indices ? graphics::VertexFormat::UByte4 : graphics::VertexFormat::UByte4Unorm;
                attribute.offset =
                    indices ? DefaultStreamBoneIndicesOffset : DefaultStreamBoneWeightsOffset;
            } else {
                attribute.format =
                    color ? graphics::VertexFormat::UByte4Unorm : graphics::VertexFormat::Float4;
                attribute.offset = color ? DefaultStreamColorOffset : DefaultStreamTexCoordOffset;
            }

            attribute.stream = static_cast<uint32>(index);
        } else {
            // 위치(0)·tangent(1)·법선(2)는 대신할 것이 없다.
            static_assert(MaterialTangentLocation == 1 && MaterialNormalLocation == 2,
                          "StaticMesh location table (Renderer 21.5)");
            return MaterialLayoutResult::MissingTangentBasis;
        }

        out.attributes[out.attributeCount++] = attribute;
    }

    return MaterialLayoutResult::Ready;
}

} // namespace rocks::render
