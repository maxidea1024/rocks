#include "MeshAssemblyHierarchy.h"

#include <Core/Math/MathUtility.h>
#include <PolyteBuild/PolyteCut.h>

#include "MeshPolyteSettings.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_assembly_hierarchy {

Vec3d PlacePoint(const PolyteAttachmentTransform& transform, const Vec3d& point) noexcept {
    return Vec3d(transform.axisX) * point.x + Vec3d(transform.axisY) * point.y +
           Vec3d(transform.axisZ) * point.z + Vec3d(transform.origin);
}

Vec3d BoxCorner(const MeshBuildBounds& bounds, uint32 corner) noexcept {
    return Vec3d((corner & 1) != 0 ? bounds.boxMax.x : bounds.boxMin.x,
                 (corner & 2) != 0 ? bounds.boxMax.y : bounds.boxMin.y,
                 (corner & 4) != 0 ? bounds.boxMax.z : bounds.boxMin.z);
}

// 바탕의 정점과, 놓인 자리마다의 부품 상자를 fn에 차례로 준다.
template <class Fn>
void VisitExtent(Span<const Vec3> positions, Span<const MeshAssemblyPartShape> parts,
                 Span<const PolyteAttachment> attachments, Fn&& fn) noexcept {
    for (const Vec3& position : positions) {
        fn(Vec3d(position));
    }

    for (const PolyteAttachment& attachment : attachments) {
        const StaticMeshBuildResult& part = *parts[attachment.part].mesh;
        if (part.indices.IsEmpty()) {
            continue;
        }

        for (uint32 corner = 0; corner < 8; ++corner) {
            fn(PlacePoint(attachment.transform, BoxCorner(part.bounds, corner)));
        }
    }
}

// first번부터 뒤에서 슬롯을 쓰는 첫 섹션의 번호다. 없으면 끝에 더한다.
Result<uint32> SectionOfSlot(uint32 slot, uint32 first,
                             Array<MeshBuildSection>& sections) noexcept {
    for (uint32 number = first; number < sections.Size(); ++number) {
        if (sections[number].materialIndex == slot) {
            return Result<uint32>::Success(number);
        }
    }

    MeshBuildSection section;
    section.materialIndex = slot;
    const auto number = static_cast<uint32>(sections.Size());
    auto added = sections.TryPushBack(section);
    return added ? Result<uint32>::Success(number) : Result<uint32>::Failure(added.Error());
}

Result<void> FillPart(const MeshAssemblyPartShape& part, uint32 firstShared, Allocator& scratch,
                      MeshAssemblySources& out) noexcept {
    const StaticMeshBuildResult& mesh = *part.mesh;
    if (!HasPolyteSections(mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint32> numbers(scratch);
    if (auto sized = numbers.TryResize(mesh.sections.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < mesh.sections.Size(); ++index) {
        const MeshBuildSection& section = mesh.sections[index];
        if (section.triangleCount == 0) {
            continue;
        }

        const uint32 slot =
            section.materialIndex < part.slots.Size() ? part.slots[section.materialIndex] : 0;
        auto number = SectionOfSlot(slot, firstShared, out.sections);
        if (!number) {
            return Result<void>::Failure(number.Error());
        }

        numbers[index] = number.Value();
    }

    PolyteSourceArrays arrays(scratch);
    if (auto filled = FillPolyteSource(mesh, numbers.View(), arrays); !filled) {
        return filled;
    }

    if (auto pushed = out.parts.TryPushBack(Move(arrays)); !pushed) {
        return pushed;
    }

    PolyteAssemblyPartInput input;
    input.vertices = PolyteVerticesOf(mesh, out.parts.Last());
    input.indices = mesh.indices.View();
    input.triangleSections = out.parts.Last().sections.View();
    return out.inputs.TryPushBack(input);
}

} // namespace mesh_assembly_hierarchy

} // namespace

bool HasMeshAssemblyParts(Span<const MeshAssemblyPartShape> parts,
                          Span<const PolyteAttachment> attachments) noexcept {
    for (const PolyteAttachment& attachment : attachments) {
        if (attachment.part >= parts.Size()) {
            return false;
        }
    }

    return true;
}

Result<void> FillMeshAssemblySources(Span<const MeshBuildSection> sections,
                                     Span<const MeshAssemblyPartShape> parts, uint32 firstShared,
                                     Allocator& scratch, MeshAssemblySources& out) noexcept {
    // 입력이 parts의 원소를 가리키므로 자리를 먼저 모두 잡는다.
    if (!out.sections.TryAppend(sections) || !out.parts.TryReserve(parts.Size()) ||
        !out.inputs.TryReserve(parts.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const MeshAssemblyPartShape& part : parts) {
        if (auto filled = mesh_assembly_hierarchy::FillPart(part, firstShared, scratch, out);
            !filled) {
            return filled;
        }
    }

    return out.sections.Size() <= PolyteMaxSections
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> BuildMeshAssemblyDag(const MeshAssemblyDagInput& input,
                                  const VirtualGeometrySettings& settings,
                                  WorkerScheduler* scheduler, Allocator& scratch, PolyteDag& dag,
                                  PolyteCookIssue& issue) noexcept {
    PolyteAssemblyInput assembly;
    assembly.mesh = MeshPolyteDagInput(settings, scheduler, &scratch);
    assembly.mesh.vertices = input.vertices;
    assembly.mesh.indices = input.indices;
    assembly.mesh.triangleSections = input.triangleSections;
    assembly.parts = input.sources->inputs.View();
    assembly.attachments = input.attachments;
    PolyteDagIssue dagIssue = PolyteDagIssue::None;
    if (auto built = BuildPolyteAssembly(assembly, dag, &dagIssue); !built) {
        if (dagIssue != PolyteDagIssue::TooManyMaterials) {
            return built;
        }

        issue = PolyteCookIssue::TooManyMaterials;
        return Result<void>::Success();
    }

    if (dag.leafTriangles == 0) {
        issue = PolyteCookIssue::Empty;
        return Result<void>::Success();
    }

    return TrimMeshPolyte(settings, dag);
}

VirtualGeometrySettings WithoutVoxels(const VirtualGeometrySettings& settings) noexcept {
    VirtualGeometrySettings triangles = settings;
    if (MeshVoxelSettings(settings).enabled) {
        triangles.shapePreservation = VirtualGeometryShapePreservation::PreserveArea;
    }

    return triangles;
}

Result<void> TakeMeshAssemblyWarnings(Span<const MeshAssemblyPartShape> parts,
                                      Span<const PolyteAttachment> attachments,
                                      const PolyteDag& dag, MeshPolyteBuild& out) noexcept {
    // 뿌리가 cluster 하나면 더 합칠 것이 없다. 붙임 하나뿐인 메시가 그렇다.
    for (const PolyteAssemblyPart& part : dag.parts) {
        if (part.unmergedAttachments == 0 || dag.rootClusters == 1) {
            continue;
        }

        const MeshUnmergedPart unmerged{part.source, part.unmergedAttachments};
        if (auto pushed = out.unmergedParts.TryPushBack(unmerged); !pushed) {
            return pushed;
        }
    }

    uint64 smallTriangles = 0;
    for (const PolyteAttachment& attachment : attachments) {
        const usize triangles = parts[attachment.part].mesh->indices.Size() / 3;
        smallTriangles += triangles <= PolyteBakedPartTriangles ? triangles : 0;
    }

    out.keptSmallParts = smallTriangles > PolyteMaxBakedTriangles;
    return Result<void>::Success();
}

Result<void> BuildMeshAssemblyFallback(const PolyteDag& dag,
                                       const VirtualGeometrySettings& settings, uint32 maxTriangles,
                                       Allocator& scratch, PolyteFallbackMesh& out,
                                       uint32& limitedTriangles) noexcept {
    limitedTriangles = 0;
    PolyteFallbackSettings target;
    target.scratch = &scratch;
    (void)ChooseMeshFallback(settings, dag, target);
    const uint32 wanted = target.targetTriangles;
    target.targetTriangles = math::Min(wanted, maxTriangles);
    if (auto built = BuildPolyteFallback(dag, target, out); !built) {
        return built;
    }

    // 오차를 목표로 줄였으면 그 오차를 넘었을 때만 상한이 정한 것이다.
    if (wanted > maxTriangles && !(target.targetError > 0.0f && out.error <= target.targetError)) {
        limitedTriangles = static_cast<uint32>(out.indices.Size() / 3);
    }

    return Result<void>::Success();
}

Result<void> ExpandMeshAssembly(const PolyteDag& dag, uint32 maxTriangles, Allocator& scratch,
                                PolyteFallbackMesh& out) noexcept {
    PolyteCutTarget target;
    target.triangles = maxTriangles;
    target.error = MeshAssemblyExpandedError * PolyteRelativeErrorUnit(dag);
    return ExpandPolyteMesh(dag, target, &scratch, out);
}

MeshBuildBounds MeasureMeshAssemblyBounds(Span<const Vec3> positions,
                                          Span<const MeshAssemblyPartShape> parts,
                                          Span<const PolyteAttachment> attachments) noexcept {
    MeshBuildBounds bounds;
    bool empty = true;
    mesh_assembly_hierarchy::VisitExtent(
        positions, parts, attachments, [&](const Vec3d& point) noexcept {
            bounds.boxMin = empty ? point
                                  : Vec3d(math::Min(bounds.boxMin.x, point.x),
                                          math::Min(bounds.boxMin.y, point.y),
                                          math::Min(bounds.boxMin.z, point.z));
            bounds.boxMax = empty ? point
                                  : Vec3d(math::Max(bounds.boxMax.x, point.x),
                                          math::Max(bounds.boxMax.y, point.y),
                                          math::Max(bounds.boxMax.z, point.z));
            empty = false;
        });
    const Vec3d center = (bounds.boxMin + bounds.boxMax) * 0.5;
    mesh_assembly_hierarchy::VisitExtent(
        positions, parts, attachments, [&](const Vec3d& point) noexcept {
            bounds.sphereRadius = math::Max(bounds.sphereRadius, (point - center).Length());
        });
    return bounds;
}

} // namespace rocks::mesh_cook
