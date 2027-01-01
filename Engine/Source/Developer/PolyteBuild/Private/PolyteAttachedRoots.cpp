#include "PolyteAttachedRoots.h"

#include "PolyteClusterAppend.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_attached_roots {

Vec3d Read(const float* values) noexcept {
    return Vec3d(values[0], values[1], values[2]);
}

// 길이를 1로 맞춰 적는다. 길이가 0이면 그대로 둔다.
void WriteUnit(const Vec3d& direction, float* values) noexcept {
    const double length = direction.Length();
    if (!(length > 0.0)) {
        return;
    }

    values[0] = static_cast<float>(direction.x / length);
    values[1] = static_cast<float>(direction.y / length);
    values[2] = static_cast<float>(direction.z / length);
}

} // namespace polyte_attached_roots

} // namespace

void WriteAttachmentInfluences(const PolyteAttachment& attachment, const PolyteVertexFormat& format,
                               Span<float> row) noexcept {
    for (uint32 index = 0; index < format.influences; ++index) {
        const uint16 weight =
            index < attachment.influenceCount ? attachment.weights[index] : uint16{0};
        const uint32 at = format.InfluenceAt(index);
        row[at] = weight != 0 ? static_cast<float>(attachment.bones[index]) : 0.0f;
        row[at + 1] = static_cast<float>(weight);
    }
}

void PlaceAttributes(const PolyteAttachment& attachment, const Placement& placement,
                     const PolyteVertexFormat& format, Span<float> row) noexcept {
    using namespace polyte_attached_roots;
    float* const normal = &row[PolyteVertexFormat::NormalAt];
    WriteUnit(placement.Normal(Read(normal)), normal);
    if (format.tangents) {
        float* const tangent = &row[PolyteVertexFormat::TangentAt];
        WriteUnit(placement.Direction(Read(tangent)), tangent);
        tangent[3] = placement.IsMirrored() ? -tangent[3] : tangent[3];
    }

    WriteAttachmentInfluences(attachment, format, row);
}

Result<void> AppendPlacedCluster(const PolyteClusterSet& from, const PolyteCluster& cluster,
                                 const PolyteAttachment& attachment, const Placement& placement,
                                 PolyteClusterSet& to) noexcept {
    if (auto appended = AppendCluster(from, cluster, to); !appended) {
        return appended;
    }

    PolyteCluster& placed = to.clusters.Last();
    const usize stride = to.format.Stride();
    for (uint32 index = 0; index < placed.vertexCount; ++index) {
        const usize vertex = usize{placed.firstVertex} + index;
        to.positions[vertex] = Vec3(placement.Point(Vec3d(to.positions[vertex])));
        PlaceAttributes(attachment, placement, to.format,
                        to.attributes.View().Slice(vertex * stride, stride));
    }

    if (placement.IsMirrored()) {
        for (uint32 triangle = 0; triangle < placed.triangleCount; ++triangle) {
            const usize first = (usize{placed.firstTriangle} + triangle) * 3;
            const uint8 kept = to.triangles[first + 1];
            to.triangles[first + 1] = to.triangles[first + 2];
            to.triangles[first + 2] = kept;
        }
    }

    placement.Box(cluster.boxMin, cluster.boxMax, placed.boxMin, placed.boxMax);
    if (!placed.IsVoxels()) {
        MeasurePolyteCluster(to, placed);
    } else {
        placed.sphere = placement.Sphere(cluster.sphere);
        placed.edgeLength = placement.Length(cluster.edgeLength);
    }

    placed.lodSphere = placement.Sphere(cluster.lodSphere);
    placed.lodError = placement.Length(cluster.lodError);
    return Result<void>::Success();
}

} // namespace rocks::polyte_build
