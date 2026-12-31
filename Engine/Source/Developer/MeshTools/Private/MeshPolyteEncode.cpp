#include "MeshPolyteEncode.h"

#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <PolyteBuild/PolyteEncode.h>

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_encode {

PolyteCookIssue IssueOf(PolyteEncodeIssue issue) noexcept {
    return issue == PolyteEncodeIssue::TooLarge        ? PolyteCookIssue::TooLarge
           : issue == PolyteEncodeIssue::PositionRange ? PolyteCookIssue::PositionRange
           : issue == PolyteEncodeIssue::TooDeep       ? PolyteCookIssue::TooDeep
                                                       : PolyteCookIssue::None;
}

} // namespace mesh_polyte_encode

} // namespace

Result<void> EncodeMeshPolyte(const PolyteDag& dag, const VirtualGeometrySettings& settings,
                              WorkerScheduler* scheduler, Allocator& scratch,
                              MeshPolyteBuild& out) noexcept {
    PolyteEncodeSettings encode;
    encode.positionPrecision = settings.positionPrecision;
    encode.normalPrecision = settings.normalPrecision;
    encode.tangentPrecision = settings.tangentPrecision;
    encode.boneWeightPrecision = settings.boneWeightPrecision;
    encode.minimumResidencyKb = settings.targetMinimumResidencyInKb;
    encode.scheduler = scheduler;
    encode.scratch = &scratch;
    PolyteEncodeIssue issue = PolyteEncodeIssue::None;
    if (auto encoded = EncodePolyteDag(dag, encode, out.encoded, &issue); !encoded) {
        out.issue = mesh_polyte_encode::IssueOf(issue);
        return out.issue == PolyteCookIssue::None ? Move(encoded) : Result<void>::Success();
    }

    out.leafTriangles = dag.leafTriangles;
    out.rootClusters = dag.rootClusters;
    return Result<void>::Success();
}

Result<void> MeasurePolyteUvDensities(const StaticMeshBuildResult& mesh,
                                      Array<float>& out) noexcept {
    if (auto sized = out.TryResize(mesh.sections.Size() * MeshUvDensityChannels); !sized) {
        return sized;
    }

    const usize vertices = mesh.positions.Size();
    const uint32 channels = math::Min(mesh.texCoordChannels, MeshUvDensityChannels);
    for (usize number = 0; number < mesh.sections.Size(); ++number) {
        const MeshBuildSection& section = mesh.sections[number];
        double area = 0.0;
        double uvAreas[MeshUvDensityChannels] = {};
        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const uint32* const corners =
                mesh.indices.Data() + section.firstIndex + usize{triangle} * 3;
            const Vec3d origin(mesh.positions[corners[0]]);
            const Vec3d first = Vec3d(mesh.positions[corners[1]]) - origin;
            const Vec3d second = Vec3d(mesh.positions[corners[2]]) - origin;
            area += Cross(first, second).Length();
            for (uint32 channel = 0; channel < channels; ++channel) {
                const Vec2* const uvs = mesh.texCoords.Data() + channel * vertices;
                const Vec2 uv = uvs[corners[0]];
                const double firstU = static_cast<double>(uvs[corners[1]].x) - uv.x;
                const double firstV = static_cast<double>(uvs[corners[1]].y) - uv.y;
                const double secondU = static_cast<double>(uvs[corners[2]].x) - uv.x;
                const double secondV = static_cast<double>(uvs[corners[2]].y) - uv.y;
                uvAreas[channel] += math::Abs(firstU * secondV - firstV * secondU);
            }
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            const double density =
                uvAreas[channel] > 0.0 ? math::Sqrt(area / uvAreas[channel]) : 0.0;
            const float stored = static_cast<float>(density);
            out[number * MeshUvDensityChannels + channel] = math::IsFinite(stored) ? stored : 0.0f;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
