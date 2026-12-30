#include "MeshPolyteAssembly.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteFallback.h>

#include "MeshPolyteEncode.h"
#include "MeshPolyteMesh.h"
#include "MeshPolyteSettings.h"
#include "MeshPolyteSource.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_assembly {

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
void VisitExtent(const MeshAssemblyShapeInput& input, const StaticMeshBuildResult& mesh,
                 Fn&& fn) noexcept {
    for (const Vec3& position : mesh.positions) {
        fn(Vec3d(position));
    }

    for (const PolyteAttachment& attachment : input.attachments) {
        const StaticMeshBuildResult& part = *input.parts[attachment.part].mesh;
        if (part.indices.IsEmpty()) {
            continue;
        }

        for (uint32 corner = 0; corner < 8; ++corner) {
            fn(PlacePoint(attachment.transform, BoxCorner(part.bounds, corner)));
        }
    }
}

// 바탕과 붙임을 모두 감싸는 상자와 구다.
MeshBuildBounds MeasureBounds(const MeshAssemblyShapeInput& input,
                              const StaticMeshBuildResult& mesh) noexcept {
    MeshBuildBounds bounds;
    bool empty = true;
    VisitExtent(input, mesh, [&](const Vec3d& point) noexcept {
        bounds.boxMin =
            empty ? point
                  : Vec3d(math::Min(bounds.boxMin.x, point.x), math::Min(bounds.boxMin.y, point.y),
                          math::Min(bounds.boxMin.z, point.z));
        bounds.boxMax =
            empty ? point
                  : Vec3d(math::Max(bounds.boxMax.x, point.x), math::Max(bounds.boxMax.y, point.y),
                          math::Max(bounds.boxMax.z, point.z));
        empty = false;
    });
    const Vec3d center = (bounds.boxMin + bounds.boxMax) * 0.5;
    VisitExtent(input, mesh, [&](const Vec3d& point) noexcept {
        bounds.sphereRadius = math::Max(bounds.sphereRadius, (point - center).Length());
    });
    return bounds;
}

// 슬롯을 쓰는 첫 섹션의 번호다. 없으면 끝에 더한다.
Result<uint32> SectionOfSlot(uint32 slot, Array<MeshBuildSection>& sections) noexcept {
    for (uint32 number = 0; number < sections.Size(); ++number) {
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

// 부품과 바탕을 계층의 입력으로 옮긴 배열이다. 입력이 이 배열을 가리킨다.
struct Sources {
    explicit Sources(Allocator& allocator) noexcept
        : sections(allocator), mesh(allocator), parts(allocator), inputs(allocator) {
    }

    // 결과의 섹션이다: 바탕의 섹션과 부품만 쓰는 슬롯이다.
    Array<MeshBuildSection> sections;
    PolyteSourceArrays mesh;
    Array<PolyteSourceArrays> parts;
    Array<PolyteAssemblyPartInput> inputs;
};

Result<void> FillPart(const MeshAssemblyPartShape& part, Allocator& scratch,
                      Sources& out) noexcept {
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
        auto number = SectionOfSlot(slot, out.sections);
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

Result<void> FillSources(const MeshAssemblyShapeInput& input, const StaticMeshBuildResult& mesh,
                         Allocator& scratch, Sources& out) noexcept {
    // 입력이 parts의 원소를 가리키므로 자리를 먼저 모두 잡는다.
    if (!HasPolyteSections(mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!out.sections.TryAppend(mesh.sections.View()) ||
        !out.parts.TryReserve(input.parts.Size()) || !out.inputs.TryReserve(input.parts.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto filled = FillPolyteSource(mesh, {}, out.mesh); !filled) {
        return filled;
    }

    for (const MeshAssemblyPartShape& part : input.parts) {
        if (auto filled = FillPart(part, scratch, out); !filled) {
            return filled;
        }
    }

    return out.sections.Size() <= PolyteMaxSections
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 계층 하나를 만들고 설정대로 자른다. 만들 수 없으면 issue를 채우고 성공이다.
Result<void> BuildDag(const MeshAssemblyShapeInput& input, const StaticMeshBuildResult& mesh,
                      const Sources& sources, const VirtualGeometrySettings& settings,
                      WorkerScheduler* scheduler, Allocator& scratch, PolyteDag& dag,
                      PolyteCookIssue& issue) noexcept {
    PolyteAssemblyInput assembly;
    assembly.mesh = MeshPolyteDagInput(settings, scheduler, &scratch);
    assembly.mesh.vertices = PolyteVerticesOf(mesh, sources.mesh);
    assembly.mesh.indices = mesh.indices.View();
    assembly.mesh.triangleSections = sources.mesh.sections.View();
    assembly.parts = sources.inputs.View();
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

// 부르는 쪽이 알릴 것을 적는다.
Result<void> TakeWarnings(const MeshAssemblyShapeInput& input, const PolyteDag& dag,
                          MeshPolyteBuild& out) noexcept {
    for (const PolyteAssemblyPart& part : dag.parts) {
        if (part.unmergedAttachments == 0) {
            continue;
        }

        const MeshUnmergedPart unmerged{part.source, part.unmergedAttachments};
        if (auto pushed = out.unmergedParts.TryPushBack(unmerged); !pushed) {
            return pushed;
        }
    }

    uint64 smallTriangles = 0;
    for (const PolyteAttachment& attachment : input.attachments) {
        const usize triangles = input.parts[attachment.part].mesh->indices.Size() / 3;
        smallTriangles += triangles <= PolyteBakedPartTriangles ? triangles : 0;
    }

    out.keptSmallParts = smallTriangles > PolyteMaxBakedTriangles;
    return Result<void>::Success();
}

// 대체 메시를 만든다. 원본에는 부품이 없으므로 설정이 줄이지 않아도 늘 만든다.
Result<void> BuildFallback(const PolyteDag& dag, const Sources& sources,
                           const VirtualGeometrySettings& settings, uint32 maxTriangles,
                           Allocator& scratch, MeshPolyteBuild& out) noexcept {
    PolyteFallbackSettings target;
    target.scratch = &scratch;
    (void)ChooseMeshFallback(settings, dag, target);
    const uint32 wanted = target.targetTriangles;
    target.targetTriangles = math::Min(wanted, maxTriangles);
    PolyteFallbackMesh fallback(scratch);
    if (auto built = BuildPolyteFallback(dag, target, fallback); !built) {
        return built;
    }

    if (auto taken = TakePolyteMesh(fallback, sources.sections.View(), scratch, out.fallback);
        !taken) {
        return taken;
    }

    // 오차를 목표로 줄였으면 그 오차를 넘었을 때만 상한이 정한 것이다.
    if (wanted > maxTriangles &&
        !(target.targetError > 0.0f && fallback.error <= target.targetError)) {
        out.limitedFallbackTriangles = static_cast<uint32>(fallback.indices.Size() / 3);
    }

    out.fallback.maxDeviation = fallback.error;
    out.fallbackError = fallback.error;
    out.hasFallback = !fallback.indices.IsEmpty();
    return Result<void>::Success();
}

Result<void> BuildExpanded(const PolyteDag& dag, const Sources& sources, uint32 maxTriangles,
                           Allocator& scratch, StaticMeshBuildResult& out) noexcept {
    PolyteCutTarget target;
    target.triangles = maxTriangles;
    target.error = MeshAssemblyExpandedError * PolyteRelativeErrorUnit(dag);
    PolyteFallbackMesh mesh(scratch);
    if (auto expanded = ExpandPolyteMesh(dag, target, &scratch, mesh); !expanded) {
        return expanded;
    }

    if (auto taken = TakePolyteMesh(mesh, sources.sections.View(), scratch, out); !taken) {
        return taken;
    }

    out.maxDeviation = mesh.error;
    return Result<void>::Success();
}

} // namespace mesh_polyte_assembly

} // namespace

Result<void> BuildAssemblyMeshPolyte(const MeshAssemblyShapeInput& input,
                                     const VirtualGeometrySettings& settings,
                                     WorkerScheduler* scheduler, Allocator* scratch,
                                     MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept {
    using namespace mesh_polyte_assembly;
    Allocator& allocator = out.fallback.positions.GetAllocator();
    Allocator& temporary = scratch != nullptr ? *scratch : allocator;
    out = MeshPolyteBuild(allocator);
    expanded = StaticMeshBuildResult(expanded.positions.GetAllocator());
    if (!AreMeshVoxelSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PolyteAttachment& attachment : input.attachments) {
        if (attachment.part >= input.parts.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    StaticMeshBuildResult displaced(temporary);
    auto moved = DisplaceStaticMesh(*input.mesh, settings, input.heightMaps, scheduler, temporary,
                                    displaced);
    if (!moved) {
        return Result<void>::Failure(moved.Error());
    }

    out.displacementTruncated = moved.Value().truncated;
    const StaticMeshBuildResult& mesh = moved.Value().displaced ? displaced : *input.mesh;
    Sources sources(temporary);
    if (auto filled = FillSources(input, mesh, temporary, sources); !filled) {
        return filled;
    }

    const bool voxels = MeshVoxelSettings(settings).enabled;
    PolyteDag dag(temporary);
    if (auto built = BuildDag(input, mesh, sources, settings, scheduler, temporary, dag, out.issue);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    if (auto warned = TakeWarnings(input, dag, out); !warned) {
        return warned;
    }

    if (auto encoded = EncodeMeshPolyte(dag, settings, scheduler, temporary, out); !encoded) {
        return encoded;
    }

    if (voxels) {
        // voxel은 다 펴야 삼각형이 되므로 상한을 지킬 수 없다(PYD86).
        VirtualGeometrySettings triangles = settings;
        triangles.shapePreservation = VirtualGeometryShapePreservation::PreserveArea;
        dag = PolyteDag(temporary);
        PolyteCookIssue issue = PolyteCookIssue::None;
        if (auto built =
                BuildDag(input, mesh, sources, triangles, scheduler, temporary, dag, issue);
            !built) {
            return built;
        }

        if (issue != PolyteCookIssue::None) {
            out.issue = issue;
            return Result<void>::Success();
        }
    }

    if (auto made = BuildExpanded(dag, sources, input.maxTriangles, temporary, expanded); !made) {
        return made;
    }

    expanded.bounds = MeasureBounds(input, mesh);
    if (out.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    if (auto measured = MeasurePolyteUvDensities(expanded, out.uvDensities); !measured) {
        return measured;
    }

    return BuildFallback(dag, sources, settings, input.maxTriangles, temporary, out);
}

} // namespace rocks::mesh_cook
