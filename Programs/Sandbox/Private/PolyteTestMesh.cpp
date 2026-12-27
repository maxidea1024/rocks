#include "PolyteTestMesh.h"

#if SANDBOX_POLYTE_BUILD
#include <PolyteBuild/PolyteDag.h>

namespace sandbox {

using namespace rocks;

namespace {

Span<const uint8> PolyteWordBytes(Span<const uint32> words) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()),
                             words.Size() * sizeof(uint32));
}

} // namespace

bool PolyteTestMesh::Build(uint32 rings, uint32 slices) noexcept {
    PolyteTestShape shape(*allocator_);
    if (!shape.MakeSphere(rings, slices)) {
        return false;
    }

    for (uint16& section : shape.sections) {
        section = 0;
    }

    PolyteDagInput input;
    input.vertices.positions = shape.positions.View();
    input.vertices.normals = shape.normals.View();
    input.indices = shape.indices.View();
    input.triangleSections = shape.sections.View();
    return Encode(input);
}

bool PolyteTestMesh::Build(const PolyteTestShape& shape, bool explicitTangents) noexcept {
    PolyteDagInput input;
    input.vertices.positions = shape.positions.View();
    input.vertices.normals = shape.normals.View();
    input.vertices.tangents = shape.tangents.View();
    input.vertices.binormalSigns = shape.binormalSigns.View();
    input.vertices.texCoordChannels = PolyteTestShape::TexCoordChannels;
    input.vertices.texCoords = shape.texCoords.View();
    input.vertices.colors = shape.colors.View();
    if (!shape.bones.IsEmpty()) {
        input.vertices.influencesPerVertex = PolyteTestShape::InfluencesPerVertex;
        input.vertices.boneCount = PolyteTestShape::BoneCount;
        input.vertices.bones = shape.bones.View();
        input.vertices.boneWeights = shape.boneWeights.View();
    }

    input.indices = shape.indices.View();
    input.triangleSections = shape.sections.View();
    input.explicitTangents = explicitTangents;
    sectionCount_ = PolyteTestShape::SectionCount;
    return shape.MeasureUvDensities(uvDensities_) && Encode(input);
}

bool PolyteTestMesh::Encode(const PolyteDagInput& input) noexcept {
    PolyteDag dag(*allocator_);
    if (!BuildPolyteDag(input, dag) || !EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded_) ||
        !AppendPolyteTables(encoded_, tables_)) {
        return false;
    }

    Array<Span<const uint8>> parts(*allocator_);
    for (uint32 page = 0; page < PageCount(); ++page) {
        const Span<const uint8> bytes = PolyteWordBytes(encoded_.PageWords(encoded_.pages[page]));
        if (!parts.TryPushBack(bytes) ||
            !pageBytes_.TryPushBack(static_cast<uint32>(bytes.Size())) ||
            (page < encoded_.rootPageCount && !rootPages_.TryAppend(bytes))) {
            return false;
        }
    }

    return source_.SetParts(parts.View()).IsOk();
}

render::RenderMeshPolyteDesc PolyteTestMesh::Desc() noexcept {
    render::RenderMeshPolyteDesc desc;
    desc.counts = PolyteTableCountsOf(encoded_);
    desc.sectionCount = sectionCount_;
    desc.positionPrecision = encoded_.positionPrecision;
    desc.normalBits = encoded_.normalBits;
    desc.tangentBits = encoded_.tangentBits;
    desc.texCoordChannels = encoded_.format.texCoordChannels;
    desc.colors = encoded_.format.colors;
    desc.uvDensities = uvDensities_.View();
    desc.tables = PolyteWordBytes(tables_.View());
    desc.pageBytes = pageBytes_.View();
    desc.rootPages = rootPages_.View();
    desc.source = &source_;
    return desc;
}

} // namespace sandbox
#endif
