#include "MeshPolyteSource.h"

#include <Core/Math/Color.h>

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_source {

constexpr float ColorByteMax = 255.0f;

} // namespace mesh_polyte_source

} // namespace

Result<void> FillPolyteSource(const StaticMeshBuildResult& mesh, Span<const uint32> sectionNumbers,
                              PolyteSourceArrays& out) noexcept {
    using mesh_polyte_source::ColorByteMax;
    if (!out.colors.TryReserve(mesh.colors.Size()) ||
        !out.sections.TryResize(mesh.indices.Size() / 3)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 메시 정점과 같이 sRGB로 부호화한 8 bit 값을 0–1로 둔다.
    for (const Vec4& color : mesh.colors) {
        const Color encoded = LinearColor(color.x, color.y, color.z, color.w).ToSRGB();
        (void)out.colors.TryPushBack(Vec4(static_cast<float>(encoded.r) / ColorByteMax,
                                          static_cast<float>(encoded.g) / ColorByteMax,
                                          static_cast<float>(encoded.b) / ColorByteMax,
                                          static_cast<float>(encoded.a) / ColorByteMax));
    }

    for (usize number = 0; number < mesh.sections.Size(); ++number) {
        const MeshBuildSection& section = mesh.sections[number];
        const usize written = sectionNumbers.IsEmpty() ? number : sectionNumbers[number];
        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            out.sections[section.firstIndex / 3 + triangle] = static_cast<uint16>(written);
        }
    }

    return Result<void>::Success();
}

PolyteSourceVertices PolyteVerticesOf(const StaticMeshBuildResult& mesh,
                                      const PolyteSourceArrays& source) noexcept {
    PolyteSourceVertices vertices;
    vertices.positions = mesh.positions.View();
    vertices.normals = mesh.normals.View();
    vertices.tangents = mesh.tangents.View();
    vertices.binormalSigns = mesh.binormalSigns.View();
    vertices.texCoordChannels = mesh.texCoordChannels;
    vertices.texCoords = mesh.texCoords.View();
    vertices.colors = source.colors.View();
    return vertices;
}

bool HasPolyteSections(const StaticMeshBuildResult& mesh) noexcept {
    if (mesh.sections.Size() > PolyteMaxSections || mesh.indices.Size() % 3 != 0) {
        return false;
    }

    for (const MeshBuildSection& section : mesh.sections) {
        if (section.firstIndex % 3 != 0 ||
            uint64{section.firstIndex} + uint64{section.triangleCount} * 3 > mesh.indices.Size()) {
            return false;
        }
    }

    return true;
}

Result<void> FillPolyteSkin(const SkinnedMeshBuildResult& mesh, PolyteSkinArrays& out) noexcept {
    out.influencesPerVertex = mesh.influencesPerVertex;
    out.boneCount = static_cast<uint32>(mesh.boneMap.Size());
    if (!out.bones.TryReserve(mesh.influences.Size()) ||
        !out.weights.TryReserve(mesh.influences.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const BoneInfluence& influence : mesh.influences) {
        (void)out.bones.TryPushBack(influence.boneIndex);
        (void)out.weights.TryPushBack(influence.weight);
    }

    return Result<void>::Success();
}

void SetPolyteSkin(const PolyteSkinArrays& skin, PolyteSourceVertices& out) noexcept {
    out.influencesPerVertex = skin.influencesPerVertex;
    out.boneCount = skin.boneCount;
    out.bones = skin.bones.View();
    out.boneWeights = skin.weights.View();
}

} // namespace rocks::mesh_cook
