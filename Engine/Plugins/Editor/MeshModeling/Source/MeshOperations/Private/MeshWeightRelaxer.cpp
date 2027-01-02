#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshWeightRelaxer.h>

namespace rocks {

namespace {

// corner에서 만나는 두 변의 코탄젠트다. 넓이가 없으면 0이다.
double CotangentAt(const Vec3d& corner, const Vec3d& first, const Vec3d& second) noexcept {
    const Vec3d toFirst = first - corner;
    const Vec3d toSecond = second - corner;
    const double twiceArea = Cross(toFirst, toSecond).Length();
    const double cotangent = twiceArea > 0.0 ? Dot(toFirst, toSecond) / twiceArea : 0.0;
    return math::IsFinite(cotangent) ? cotangent : 0.0;
}

} // namespace

MeshWeightRelaxer::MeshWeightRelaxer(Allocator& allocator) noexcept
    : edges_(allocator), sum_(allocator) {
}

Result<void> MeshWeightRelaxer::Build(const DynamicMesh& mesh) noexcept {
    mesh_ = nullptr;
    edges_.Clear();
    if (auto sized = edges_.TryResize(mesh.EdgeIdLimit()); !sized) {
        return sized;
    }

    for (const uint32 edge : mesh.Edges()) {
        const MeshIndexPair ends = mesh.EdgeVertices(edge);
        const MeshIndexPair sides = mesh.EdgeTriangles(edge);
        double weight = 0.0;
        for (uint32 side = 0; side < 2; ++side) {
            if (sides[side] == InvalidMeshId) {
                continue;
            }

            const MeshIndexTriple corners = mesh.TriangleVertices(sides[side]);
            const uint32 opposite = 3 - corners.IndexOf(ends[0]) - corners.IndexOf(ends[1]);
            weight += 0.5 * CotangentAt(mesh.Position(corners[opposite]), mesh.Position(ends[0]),
                                        mesh.Position(ends[1]));
        }

        edges_[edge] = static_cast<float>(math::Max(weight, 0.0));
    }

    mesh_ = &mesh;
    return Result<void>::Success();
}

Result<void> MeshWeightRelaxer::Add(uint32 bone, float weight) noexcept {
    for (EditedBoneWeight& item : sum_) {
        if (item.bone == bone) {
            item.weight += weight;
            return Result<void>::Success();
        }
    }

    return sum_.TryPushBack({bone, weight});
}

Result<void> MeshWeightRelaxer::Relax(Span<const uint32> vertices, Span<const float> amounts,
                                      Span<const EditedBoneWeights> weights,
                                      Array<EditedBoneWeights>& out) noexcept {
    if (mesh_ == nullptr || vertices.Size() != amounts.Size() ||
        weights.Size() != mesh_->VertexIdLimit()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.TryResize(vertices.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < vertices.Size(); ++index) {
        const uint32 vertex = vertices[index];
        float total = 0.0f;
        uint32 neighbors = 0;
        for (const uint32 edge : mesh_->VertexEdges(vertex)) {
            total += edges_[edge];
            ++neighbors;
        }

        out[index] = weights[vertex];
        if (neighbors == 0) {
            continue;
        }

        // 자기 값을 먼저 넣는다. 0으로 기억한 본도 남는다.
        const float amount = math::Clamp(amounts[index], 0.0f, 1.0f);
        sum_.Clear();
        for (const EditedBoneWeight& item : weights[vertex].Items()) {
            if (auto added = Add(item.bone, item.weight * (1.0f - amount)); !added) {
                return added;
            }
        }

        const bool isEven = !(total > 0.0f);
        for (const uint32 edge : mesh_->VertexEdges(vertex)) {
            const float share =
                amount * (isEven ? 1.0f / static_cast<float>(neighbors) : edges_[edge] / total);
            for (const EditedBoneWeight& item : weights[mesh_->OtherVertex(edge, vertex)].Items()) {
                if (share * item.weight > 0.0f) {
                    if (auto added = Add(item.bone, share * item.weight); !added) {
                        return added;
                    }
                }
            }
        }

        out[index] = EditedBoneWeights::FromItems(sum_.View());
    }

    return Result<void>::Success();
}

} // namespace rocks
