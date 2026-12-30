#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshSectionBounds.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector3.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/MeshSectionEditing.h>

// 섹션 경계다(Docs/Design/MeshEditor 13.5절 3). 섹션 번호는 원본의 다각형 묶음 번호다.
namespace rocks::editor {

MeshSectionBounds::MeshSectionBounds(Allocator& allocator) noexcept : boxes_(allocator) {
}

void MeshSectionBounds::Start(EditDocument& document, EditCommands& commands,
                              ObjectHandle mesh) noexcept {
    target_.Set(MeshEditorKind::Skeletal, document, commands, mesh);
    document_ = &document;
    read_ = false;
}

void MeshSectionBounds::Release() noexcept {
    target_.Reset();
    document_ = nullptr;
    boxes_.Clear();
    read_ = false;
}

Optional<Box<double>> MeshSectionBounds::Find(MeshSectionRef section) noexcept {
    if (document_ == nullptr) {
        return Optional<Box<double>>();
    }

    if (!read_ || lod_ != section.lod || revision_ != document_->Revision()) {
        read_ = false;
        if (auto read = Read(section.lod); !read) {
            Log::Warning(LogEditorMesh,
                         "The bounds of section {Section} could not be read from the source of LOD "
                         "{Lod} ({Error})",
                         section.section, section.lod, ErrorCodeName(read.Error()));
            return Optional<Box<double>>();
        }

        read_ = true;
        lod_ = section.lod;
        revision_ = document_->Revision();
    }

    return section.section < boxes_.Size() && boxes_[section.section].IsValid()
               ? Optional<Box<double>>(boxes_[section.section])
               : Optional<Box<double>>();
}

Result<void> MeshSectionBounds::Read(uint32 lod) noexcept {
    MeshSource source(boxes_.GetAllocator());
    const auto load = [this, lod, &source](const MeshView& view) noexcept -> Result<bool> {
        const SkeletalMesh& mesh = *view.skeletalMesh;
        const MeshSourceData* data =
            lod < mesh.sourceLods.Size() ? SectionSourceOf(mesh, lod) : nullptr;
        if (data == nullptr) {
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        auto loaded = target_.LoadSource(*data, source);
        return loaded ? Result<bool>::Success(false) : Result<bool>::Failure(loaded.Error());
    };
    if (auto visited = target_.Visit(false, MeshVisitor::CreateLambda(load)); !visited) {
        return Result<void>::Failure(visited.Error());
    }

    boxes_.Clear();
    for (uint32 group = 0; group < source.Count(MeshElement::PolygonGroup); ++group) {
        if (auto added = boxes_.TryPushBack(Box<double>::Empty()); !added) {
            return added;
        }
    }

    const MeshSource& mesh = source;
    const Span<const Vec3> positions = mesh.Positions();
    const Span<const uint32> vertices = mesh.CornerVertices();
    const Span<const uint32> groups = mesh.PolygonGroups();
    for (uint32 polygon = 0; polygon < groups.Size(); ++polygon) {
        Box<double>& box = boxes_[groups[polygon]];
        for (const uint32 corner : mesh.PolygonCorners(polygon)) {
            box = box.ExpandedToInclude(Vec3d(positions[vertices[corner]]));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
