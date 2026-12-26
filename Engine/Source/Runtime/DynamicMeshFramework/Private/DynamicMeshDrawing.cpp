// 편집 메시를 그리는 장면 메시를 만들고 고치기다(Docs/Design/DynamicMesh 6.4절).
#include "DynamicMeshDrawing.h"

#include "DynamicMeshDrawVertices.h"

#include <Core/Move.h>

namespace rocks::detail {
namespace {

// 정점만 고칠 때 한 번에 만드는 삼각형의 수다. 큰 메시에서도 임시 메모리가 작다.
constexpr usize DrawUpdateTriangles = 4096;

// 정점을 나눠 쓰지 않으므로 index는 정점의 차례 그대로다.
Result<void> AddDrawIndices(const DynamicMeshDrawLayout& layout, Array<uint32>& indices,
                            Array<SceneMeshSection>& sections) noexcept {
    if (auto resized = indices.TryResize(layout.Triangles().Size() * 3); !resized) {
        return resized;
    }

    for (usize index = 0; index < indices.Size(); ++index) {
        indices[index] = static_cast<uint32>(index);
    }

    if (auto reserved = sections.TryReserve(layout.Sections().Size()); !reserved) {
        return reserved;
    }

    for (const DynamicMeshDrawSection& section : layout.Sections()) {
        SceneMeshSection part;
        part.firstIndex = section.firstTriangle * 3;
        part.triangleCount = section.triangleCount;
        (void)sections.TryPushBack(part);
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
