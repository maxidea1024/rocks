#include "PolyteTestMesh.h"

#if SANDBOX_POLYTE_BUILD
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteDisplace.h>

namespace sandbox {

using namespace rocks;

namespace {

Span<const uint8> PolyteWordBytes(Span<const uint32> words) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()),
                             words.Size() * sizeof(uint32));
}

// shape의 정점 값이다. 본의 영향은 담지 않는다.
PolyteSourceVertices SourceVertices(const PolyteTestShape& shape) noexcept {
    PolyteSourceVertices vertices;
    vertices.positions = shape.positions.View();
    vertices.normals = shape.normals.View();
    vertices.tangents = shape.tangents.View();
    vertices.binormalSigns = shape.binormalSigns.View();
    vertices.texCoordChannels = PolyteTestShape::TexCoordChannels;
    vertices.texCoords = shape.texCoords.View();
    vertices.colors = shape.colors.View();
    return vertices;
}

// shape의 삼각형과, 본이 있으면 그 영향이다. shape가 사는 동안만 쓴다.
PolyteDagInput DagInput(const PolyteTestShape& shape, bool explicitTangents,
                        const PolyteVoxelSettings& voxels) noexcept {
    PolyteDagInput input;
    input.voxels = voxels;
    input.vertices = SourceVertices(shape);
    if (!shape.bones.IsEmpty()) {
        input.vertices.influencesPerVertex = PolyteTestShape::InfluencesPerVertex;
        input.vertices.boneCount = PolyteTestShape::BoneCount;
        input.vertices.bones = shape.bones.View();
        input.vertices.boneWeights = shape.boneWeights.View();
    }

    input.indices = shape.indices.View();
    input.triangleSections = shape.sections.View();
    input.explicitTangents = explicitTangents;
    return input;
}

Quatd RandomTurn(RandomStream& random) noexcept {
    const double angle = random.NextFloatInRange(0.0f, 2.0f * math::Pi<float>);
    return Quatd::FromUnitAxisAngle(
        random.NextFloatInRange(0.0f, 1.0f) < 0.5f ? Vec3d(0.6, 0.0, 0.8) : Vec3d(0.0, 0.8, -0.6),
        angle);
}

// 배율이 0.35보다 작고 자리가 60 cm 안이라 부품이 반지름 100 cm 공을 넘지 않는다.
PolyteAttachmentTransform AttachmentPlace(RandomStream& random, bool mirrored) noexcept {
    const auto scale = [&random]() noexcept {
        return static_cast<double>(random.NextFloatInRange(0.2f, 0.35f));
    };
    const double x = scale();
    const double y = scale();
    const double z = scale();
    const Quatd before = RandomTurn(random);
    const Quatd after = RandomTurn(random);
    const Mat4d matrix =
        MakeRotation(before) * Mat4d::Scale(Vec3d(mirrored ? -x : x, y, z)) * MakeRotation(after);
    const Vec3d away = MakeRotation(RandomTurn(random) * RandomTurn(random))
                           .TransformVector(Vec3d(random.NextFloatInRange(30.0f, 60.0f), 0.0, 0.0));
    PolyteAttachmentTransform transform;
    transform.axisX = Vec3(matrix.TransformVector(Vec3d(1.0, 0.0, 0.0)));
    transform.axisY = Vec3(matrix.TransformVector(Vec3d(0.0, 1.0, 0.0)));
    transform.axisZ = Vec3(matrix.TransformVector(Vec3d(0.0, 0.0, 1.0)));
    transform.origin = Vec3(away);
    return transform;
}

bool MakeHeightMap(PolyteHeightMap& map, Allocator& allocator) noexcept {
    PolyteHeightMapSettings settings;
    settings.width = 512;
    settings.height = 256;
    settings.center = PolyteTestShape::DisplacementCenter;
    settings.magnitude = PolyteTestShape::DisplacementMagnitude;
    Array<float> texels(allocator);
    if (!texels.TryReserve(usize{settings.width} * settings.height)) {
        return false;
    }

    for (uint32 y = 0; y < settings.height; ++y) {
        for (uint32 x = 0; x < settings.width; ++x) {
            const Vec2 center((static_cast<float>(x) + 0.5f) / static_cast<float>(settings.width),
                              (static_cast<float>(y) + 0.5f) / static_cast<float>(settings.height));
            (void)texels.TryPushBack(PolyteTestShape::DisplacementHeight(center));
        }
    }

    return map.Build(settings, Move(texels)).IsOk();
}

} // namespace

bool BakePolyteDisplacement(const PolyteTestShape& coarse, PolyteTestShape& out) noexcept {
    Allocator& allocator = out.positions.GetAllocator();
    PolyteHeightMap map(allocator);
    if (!MakeHeightMap(map, allocator)) {
        return false;
    }

    // 목표 오차가 0.15 cm쯤으로, 화면에서 픽셀보다 작다.
    constexpr float RelativeError = 0.02f;
    const PolyteHeightMap* const maps[PolyteTestShape::SectionCount] = {&map, nullptr};
    PolyteDisplaceInput input;
    input.vertices = SourceVertices(coarse);
    input.indices = coarse.indices.View();
    input.triangleSections = coarse.sections.View();
    input.maps = Span<const PolyteHeightMap* const>(maps);
    input.relativeError = RelativeError;
    PolyteFallbackMesh mesh(allocator);
    if (!DisplacePolyteMesh(input, mesh)) {
        return false;
    }

    const PolyteVertexFormat& format = mesh.format;
    const usize stride = format.Stride();
    if (!format.tangents || !format.colors ||
        format.texCoordChannels != PolyteTestShape::TexCoordChannels) {
        return false;
    }

    const usize count = mesh.positions.Size();
    if (!out.positions.TryAppend(mesh.positions.View()) || !out.normals.TryResize(count) ||
        !out.tangents.TryResize(count) || !out.binormalSigns.TryResize(count) ||
        !out.colors.TryResize(count) ||
        !out.texCoords.TryResize(count * PolyteTestShape::TexCoordChannels) ||
        !out.indices.TryAppend(mesh.indices.View()) ||
        !out.sections.TryReserve(mesh.indices.Size() / 3)) {
        return false;
    }

    for (usize vertex = 0; vertex < count; ++vertex) {
        const float* const values = &mesh.attributes[vertex * stride];
        const float* const tangent = values + PolyteVertexFormat::TangentAt;
        const float* const color = values + format.ColorAt();
        out.normals[vertex] = Vec3(values[0], values[1], values[2]);
        out.tangents[vertex] = Vec3(tangent[0], tangent[1], tangent[2]);
        out.binormalSigns[vertex] = tangent[3];
        out.colors[vertex] = Vec4(color[0], color[1], color[2], color[3]);
        for (uint32 channel = 0; channel < PolyteTestShape::TexCoordChannels; ++channel) {
            const float* const uv = values + format.UvAt(channel);
            out.texCoords[channel * count + vertex] = Vec2(uv[0], uv[1]);
        }
    }

    for (const PolyteFallbackSection& section : mesh.sections) {
        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            (void)out.sections.TryPushBack(static_cast<uint16>(section.section));
        }
    }

    return true;
}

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
    return Build(input, 1, PolyteEncodeSettings{});
}

bool PolyteTestMesh::Build(const PolyteTestShape& shape, bool explicitTangents) noexcept {
    return Build(shape, explicitTangents, PolyteVoxelSettings{});
}

bool PolyteTestMesh::BuildVoxels(const PolyteTestShape& shape,
                                 const PolyteVoxelSettings& voxels) noexcept {
    return Build(shape, false, voxels) && encoded_.voxelClusterCount != 0;
}

bool PolyteTestMesh::Build(const PolyteTestShape& shape, bool explicitTangents,
                           const PolyteVoxelSettings& voxels) noexcept {
    return shape.MeasureUvDensities(uvDensities_) &&
           Build(DagInput(shape, explicitTangents, voxels), PolyteTestShape::SectionCount,
                 PolyteEncodeSettings{});
}

bool PolyteTestMesh::BuildAssembly(const PolyteTestShape& base,
                                   Span<const PolyteTestShape* const> parts, uint32 count,
                                   const PolyteVoxelSettings& voxels) noexcept {
    Array<PolyteAssemblyPartInput> inputs(*allocator_);
    for (const PolyteTestShape* const part : parts) {
        PolyteAssemblyPartInput input;
        input.vertices = SourceVertices(*part);
        input.indices = part->indices.View();
        input.triangleSections = part->sections.View();
        if (!inputs.TryPushBack(input)) {
            return false;
        }
    }

    RandomStream random(17);
    Array<PolyteAttachment> attachments(*allocator_);
    for (uint32 index = 0; index < count; ++index) {
        PolyteAttachment attachment;
        attachment.part = index % static_cast<uint32>(parts.Size());
        attachment.transform = AttachmentPlace(random, index % 3 == 2);
        if (!base.bones.IsEmpty()) {
            attachment.influenceCount = 2;
            attachment.bones[0] = static_cast<uint16>(index % PolyteTestShape::BoneCount);
            attachment.bones[1] = static_cast<uint16>((index + 3) % PolyteTestShape::BoneCount);
            attachment.weights[0] = 3000;
            attachment.weights[1] = 1000;
        }

        if (!attachments.TryPushBack(attachment)) {
            return false;
        }
    }

    PolyteAssemblyInput input;
    input.mesh = DagInput(base, false, voxels);
    input.parts = inputs.View();
    input.attachments = attachments.View();
    PolyteDag dag(*allocator_);
    return base.MeasureUvDensities(uvDensities_) && BuildPolyteAssembly(input, dag) &&
           Encode(dag, PolyteTestShape::SectionCount, PolyteEncodeSettings{}) &&
           encoded_.attachments.Size() == count &&
           (!voxels.enabled || encoded_.voxelClusterCount != 0);
}

bool PolyteTestMesh::Build(const PolyteDagInput& input, uint32 sectionCount,
                           const PolyteEncodeSettings& settings) noexcept {
    PolyteDag dag(*allocator_);
    return BuildPolyteDag(input, dag) && Encode(dag, sectionCount, settings);
}

bool PolyteTestMesh::Encode(const PolyteDag& dag, uint32 sectionCount,
                            const PolyteEncodeSettings& settings) noexcept {
    sectionCount_ = sectionCount;
    if (!EncodePolyteDag(dag, settings, encoded_) || !AppendPolyteTables(encoded_, tables_)) {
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
    desc.voxels = encoded_.voxelClusterCount != 0;
    desc.uvDensities = uvDensities_.View();
    desc.tables = PolyteWordBytes(tables_.View());
    desc.pageBytes = pageBytes_.View();
    desc.rootPages = rootPages_.View();
    desc.source = &source_;
    return desc;
}

} // namespace sandbox
#endif
