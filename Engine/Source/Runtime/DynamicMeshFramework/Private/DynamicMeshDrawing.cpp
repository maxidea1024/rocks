// 편집 메시를 그리는 장면 메시를 만들고 고치기다(Docs/Design/DynamicMesh 6.4절).
#include "DynamicMeshDrawing.h"

#include "DynamicMeshDrawVertices.h"

#include <Core/Move.h>

namespace rocks::detail {
namespace {

// 정점만 고칠 때 한 번에 만드는 삼각형의 수다. 큰 메시에서도 임시 메모리가 작다.
constexpr usize DrawUpdateTriangles = 4096;

// 구간마다 앞면을 모두 놓고, 양면이면 같은 정점을 거꾸로 도는 삼각형을 뒤에 놓는다.
Result<void> AddDrawIndices(const DynamicMeshDrawLayout& layout, Array<uint32>& indices,
                            Array<SceneMeshSection>& sections) noexcept {
    const uint32 sides = layout.IsTwoSided() ? 2 : 1;
    if (auto reserved = indices.TryReserve(layout.Triangles().Size() * 3 * sides); !reserved) {
        return reserved;
    }

    if (auto reserved = sections.TryReserve(layout.Sections().Size()); !reserved) {
        return reserved;
    }

    for (const DynamicMeshDrawSection& section : layout.Sections()) {
        SceneMeshSection part;
        part.firstIndex = static_cast<uint32>(indices.Size());
        part.triangleCount = section.triangleCount * sides;
        (void)sections.TryPushBack(part);
        for (uint32 side = 0; side < sides; ++side) {
            const uint32 second = side == 0 ? 1 : 2;
            for (uint32 index = 0; index < section.triangleCount; ++index) {
                const uint32 vertex = (section.firstTriangle + index) * 3;
                (void)indices.TryPushBack(vertex);
                (void)indices.TryPushBack(vertex + second);
                (void)indices.TryPushBack(vertex + 3 - second);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<DynamicMeshDrawChange>
DynamicMeshDrawing::Refresh(const DynamicMesh& mesh,
                            const DynamicMeshDrawOptions& options) noexcept {
    auto applied = Apply(mesh, options);
    if (!applied) {
        Release();
    }

    return applied;
}

Result<DynamicMeshDrawChange>
DynamicMeshDrawing::Apply(const DynamicMesh& mesh, const DynamicMeshDrawOptions& options) noexcept {
    using Applied = Result<DynamicMeshDrawChange>;
    DynamicMeshDrawLayout next(mesh.GetAllocator());
    if (auto built = next.Build(mesh, options); !built) {
        return Applied::Failure(built.Error());
    }

    const auto updated = ApplyVertices(next, mesh, options);
    if (!updated) {
        return Applied::Failure(updated.Error());
    }

    if (updated.Value()) {
        return Applied::Success(DynamicMeshDrawChange::VerticesUpdated);
    }

    if (next.Triangles().IsEmpty()) {
        mesh_.Reset();
    } else if (auto created = Create(next, mesh, options); !created) {
        return Applied::Failure(created.Error());
    }

    layout_ = Move(next);
    return Applied::Success(DynamicMeshDrawChange::MeshReplaced);
}

Result<bool> DynamicMeshDrawing::ApplyVertices(const DynamicMeshDrawLayout& next,
                                               const DynamicMesh& mesh,
                                               const DynamicMeshDrawOptions& options) noexcept {
    if (!mesh_ || !next.IsSame(layout_)) {
        return Result<bool>::Success(false);
    }

    const auto updated = UpdateVertices(mesh, options);
    return updated ? Result<bool>::Success(true) : Result<bool>::Failure(updated.Error());
}

Result<bool> DynamicMeshDrawing::TryUpdate(const DynamicMesh& mesh,
                                           const DynamicMeshDrawOptions& options) noexcept {
    DynamicMeshDrawLayout next(mesh.GetAllocator());
    auto updated = Result<bool>::Success(false);
    if (auto built = next.Build(mesh, options); !built) {
        updated = Result<bool>::Failure(built.Error());
    } else {
        updated = ApplyVertices(next, mesh, options);
    }

    if (!updated) {
        Release();
    }

    return updated;
}

Result<void> DynamicMeshDrawing::Create(const DynamicMeshDrawLayout& layout,
                                        const DynamicMesh& mesh,
                                        const DynamicMeshDrawOptions& options) noexcept {
    Allocator& allocator = mesh.GetAllocator();
    DynamicMeshDrawVertices drawn(allocator);
    if (auto prepared = drawn.Prepare(mesh, options, layout.UvChannels()); !prepared) {
        return prepared;
    }

    if (auto made = drawn.Make(layout.Triangles()); !made) {
        return made;
    }

    Array<uint32> indices(allocator);
    Array<SceneMeshSection> sections(allocator);
    if (auto added = AddDrawIndices(layout, indices, sections); !added) {
        return added;
    }

    SceneMeshDesc desc;
    desc.vertices = drawn.Vertices();
    for (usize channel = 0; channel < SceneMeshDesc::MaxExtraUvs; ++channel) {
        desc.extraUvs[channel] = drawn.ExtraUvs(channel);
    }

    desc.indices = indices.View();
    desc.sections = sections.View();
    auto created = SceneMesh::TryCreate(desc);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    mesh_ = Move(created.Value());
    return Result<void>::Success();
}

Result<void> DynamicMeshDrawing::UpdateVertices(const DynamicMesh& mesh,
                                                const DynamicMeshDrawOptions& options) noexcept {
    DynamicMeshDrawVertices drawn(mesh.GetAllocator());
    if (auto prepared = drawn.Prepare(mesh, options, layout_.UvChannels()); !prepared) {
        return prepared;
    }

    const Span<const uint32> triangles = layout_.Triangles();
    for (usize first = 0; first < triangles.Size(); first += DrawUpdateTriangles) {
        const usize left = triangles.Size() - first;
        const usize count = left < DrawUpdateTriangles ? left : DrawUpdateTriangles;
        if (auto made = drawn.Make(triangles.Slice(first, count)); !made) {
            return made;
        }

        const Span<const Vec2> extraUvs[SceneMeshDesc::MaxExtraUvs] = {
            drawn.ExtraUvs(0), drawn.ExtraUvs(1), drawn.ExtraUvs(2)};
        if (auto updated =
                mesh_->UpdateVertices(static_cast<uint32>(first * 3), drawn.Vertices(), extraUvs);
            !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

void DynamicMeshDrawing::Release() noexcept {
    mesh_.Reset();
    layout_.Clear();
}

} // namespace rocks::detail
