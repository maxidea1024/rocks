#include <PolyteBuild/PolyteAssembly.h>

#include <Core/Math/MathUtility.h>
#include <Platform/FloatingPointEnvironment.h>

#include "PolyteAttachedRoots.h"
#include "PolyteDagBuilder.h"
#include "PolyteSourceInput.h"
#include "PolyteSphereMath.h"

namespace rocks {

namespace {

namespace polyte_assembly {

using namespace polyte_build;

constexpr uint32 NoPart = NumericLimits<uint32>::Max();

Result<void> OutOfMemory() noexcept {
    return Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 정점마다 이어 놓은 메시다.
struct Gathered {
    explicit Gathered(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator), sections(allocator) {
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    Array<uint16> sections;
};

class AssemblyBuilder {
public:
    AssemblyBuilder(const PolyteAssemblyInput& input, Allocator& scratch, PolyteDag& dag,
                    PolyteDagIssue& issue) noexcept
        : input_(input), scratch_(scratch), dag_(dag), issue_(issue), uses_(scratch),
          partNumbers_(scratch), surfaces_(scratch), surfaceList_(scratch), roots_(scratch),
          extents_(scratch), placements_(scratch), dropped_(scratch) {
    }

    Result<void> Run() noexcept {
        if (auto chosen = ChooseParts(); !chosen) {
            return chosen;
        }

        if (auto built = BuildParts(); !built) {
            return built;
        }

        if (auto attached = Attach(); !attached) {
            return attached;
        }

        return BuildMesh();
    }

private:
    const PolyteAssemblyPartInput& PartOf(const PolyteAttachment& attachment) const noexcept {
        return input_.parts[attachment.part];
    }

    bool IsSmall(const PolyteAssemblyPartInput& part) const noexcept {
        return part.indices.Size() / 3 <= PolyteBakedPartTriangles;
    }

    // 부품마다 쓰이는 수와 정점 형식, 작은 부품을 바탕 메시에 넣을지를 정한다.
    Result<void> ChooseParts() noexcept {
        const PolyteSourceVertices& mesh = input_.mesh.vertices;
        if (!FillArray(uses_, input_.parts.Size(), uint32{0}) ||
            !FillArray(partNumbers_, input_.parts.Size(), NoPart)) {
            return OutOfMemory();
        }

        PolyteVertexFormat format = ChooseSourceFormat(mesh, input_.mesh.explicitTangents);
        CountSections(input_.mesh.triangleSections);
        uint64 smallTriangles = 0;
        for (const PolyteAttachment& attachment : input_.attachments) {
            const PolyteAssemblyPartInput& part = PartOf(attachment);
            ++uses_[attachment.part];
            smallTriangles += IsSmall(part) ? part.indices.Size() / 3 : 0;
            format.influences = math::Max(format.influences, attachment.influenceCount);
        }

        bakes_ = smallTriangles <= PolyteMaxBakedTriangles;
        for (usize index = 0; index < input_.parts.Size(); ++index) {
            if (uses_[index] == 0) {
                continue;
            }

            const PolyteAssemblyPartInput& part = input_.parts[index];
            format.colors = format.colors || !part.vertices.colors.IsEmpty();
            format.texCoordChannels =
                math::Max(format.texCoordChannels, part.vertices.texCoordChannels);
            CountSections(part.triangleSections);
        }

        dag_.set.format = format;
        dag_.boneCount = mesh.boneCount;
        dag_.set.voxelRoughness =
            input_.mesh.voxels.enabled && input_.mesh.voxels.normalDistribution;
        dag_.set.voxelCoverage = input_.mesh.voxels.enabled && input_.mesh.voxels.opacity;
        return Result<void>::Success();
    }

    void CountSections(Span<const uint16> sections) noexcept {
        for (const uint16 section : sections) {
            sectionCount_ = math::Max(sectionCount_, uint32{section} + 1);
        }
    }

    // 부품마다 계층을 만든다. 남는 삼각형이 없는 부품은 뺀다.
    Result<void> BuildParts() noexcept {
        // 표면의 주소를 나눠 주므로 자리를 먼저 잡는다.
        if (!surfaces_.TryReserve(input_.parts.Size())) {
            return OutOfMemory();
        }

        for (uint32 index = 0; index < input_.parts.Size(); ++index) {
            const PolyteAssemblyPartInput& part = input_.parts[index];
            if (uses_[index] == 0 || part.indices.IsEmpty() || (bakes_ && IsSmall(part))) {
                continue;
            }

            if (auto built = BuildPart(index, part); !built) {
                return built;
            }
        }

        return Result<void>::Success();
    }

    Result<void> BuildPart(uint32 source, const PolyteAssemblyPartInput& input) noexcept {
        auto surface = surfaces_.TryEmplaceBack(scratch_);
        if (!surface) {
            return OutOfMemory();
        }

        Array<float> attributes(scratch_);
        if (auto gathered = GatherAttributes(input.vertices, dag_.set.format, attributes);
            !gathered) {
            return gathered;
        }

        if (auto built = FillSurface(input.vertices.positions, attributes.View(), input.indices,
                                     input.triangleSections, *surface.Value());
            !built) {
            return built;
        }

        PolyteAssemblyPart part;
        part.source = source;
        part.firstCluster = static_cast<uint32>(dag_.set.clusters.Size());
        part.firstGroup = static_cast<uint32>(dag_.groups.Size());
        DagBuilder builder(input_.mesh, sectionCount_, *surface.Value(), {}, dropped_, scratch_,
                           dag_, issue_);
        if (auto built = builder.Run(false); !built) {
            return built;
        }

        if (builder.Leaves().empty) {
            (void)surfaces_.TryPopBack();
            return Result<void>::Success();
        }

        part.clusterCount = static_cast<uint32>(dag_.set.clusters.Size()) - part.firstCluster;
        part.groupCount = static_cast<uint32>(dag_.groups.Size()) - part.firstGroup;
        part.rootClusters = static_cast<uint32>(builder.Roots().Size());
        part.leafTriangles = builder.Leaves().triangleCount;
        partNumbers_[source] = static_cast<uint32>(dag_.parts.Size());
        if (!dag_.parts.TryPushBack(part) || !surfaceList_.TryPushBack(surface.Value()) ||
            !extents_.TryPushBack(builder.Leaves())) {
            return OutOfMemory();
        }

        return MeasureRoots(builder.Roots(), builder.Leaves());
    }

    Result<void> MeasureRoots(Span<const uint32> clusters, const LeafExtent& extent) noexcept {
        PartRoots roots(scratch_);
        Array<PolyteSphere> spheres(scratch_);
        Array<PolyteSphere> lodSpheres(scratch_);
        for (const uint32 number : clusters) {
            const PolyteCluster& cluster = dag_.set.clusters[number];
            roots.lodError = math::Max(roots.lodError, cluster.lodError);
            roots.level = math::Max(roots.level, cluster.level);
            if (!roots.clusters.TryPushBack(number) || !spheres.TryPushBack(cluster.sphere) ||
                !lodSpheres.TryPushBack(cluster.lodSphere)) {
                return OutOfMemory();
            }
        }

        roots.sphere = EncloseSpheres(spheres.View());
        roots.lodSphere = EncloseSpheres(lodSpheres.View());
        roots.boxMin = extent.boxMin;
        roots.boxMax = extent.boxMax;
        return roots_.TryPushBack(Move(roots));
    }

    // 결과에 남는 붙임을 적는다. 입력의 차례 그대로다.
    Result<void> Attach() noexcept {
        for (const PolyteAttachment& attachment : input_.attachments) {
            const uint32 part = partNumbers_[attachment.part];
            if (part == NoPart) {
                continue;
            }

            PolyteAttachment kept = attachment;
            kept.part = part;
            kept.group = 0;
            const Placement placement(attachment.transform);
            kept.stretch = placement.Stretch();
            if (!dag_.attachments.TryPushBack(kept) || !placements_.TryPushBack(placement)) {
                return OutOfMemory();
            }
        }

        return Result<void>::Success();
    }

    Result<void> BuildMesh() noexcept {
        Gathered mesh(scratch_);
        const PolyteDagInput& base = input_.mesh;
        if (!mesh.positions.TryAppend(base.vertices.positions) ||
            !mesh.indices.TryAppend(base.indices) ||
            !mesh.sections.TryAppend(base.triangleSections) ||
            !GatherAttributes(base.vertices, dag_.set.format, mesh.attributes)) {
            return OutOfMemory();
        }

        for (const PolyteAttachment& attachment : input_.attachments) {
            if (bakes_ && IsSmall(PartOf(attachment))) {
                if (auto baked = Bake(attachment, mesh); !baked) {
                    return baked;
                }
            }
        }

        VoxelSurface surface(scratch_);
        if (auto built = FillSurface(mesh.positions.View(), mesh.attributes.View(),
                                     mesh.indices.View(), mesh.sections.View(), surface);
            !built) {
            return built;
        }

        AttachedParts parts;
        parts.roots = roots_.View();
        parts.surfaces = surfaceList_.View();
        parts.placements = placements_.View();
        DagBuilder builder(base, sectionCount_, surface, parts, dropped_, scratch_, dag_, issue_);
        if (auto built = builder.Run(true); !built) {
            return built;
        }

        MeasureMesh(builder.Leaves());
        for (const PolyteAttachment& attachment : dag_.attachments) {
            dag_.parts[attachment.part].unmergedAttachments +=
                dag_.groups[attachment.group].root ? 1 : 0;
        }

        return Result<void>::Success();
    }

    // 작은 부품의 삼각형을 놓인 자리 그대로 바탕 메시에 넣는다.
    Result<void> Bake(const PolyteAttachment& attachment, Gathered& mesh) noexcept {
        const PolyteAssemblyPartInput& part = PartOf(attachment);
        const Placement placement(attachment.transform);
        const usize stride = dag_.set.format.Stride();
        const usize firstVertex = mesh.positions.Size();
        const usize firstValue = mesh.attributes.Size();
        const usize vertices = part.vertices.positions.Size();
        if (firstVertex + vertices >= NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!mesh.positions.TryAppend(part.vertices.positions) ||
            !GatherAttributes(part.vertices, dag_.set.format, mesh.attributes) ||
            !mesh.sections.TryAppend(part.triangleSections)) {
            return OutOfMemory();
        }

        for (usize vertex = 0; vertex < vertices; ++vertex) {
            Vec3& position = mesh.positions[firstVertex + vertex];
            position = Vec3(placement.Point(Vec3d(position)));
            PlaceAttributes(attachment, placement, dag_.set.format,
                            mesh.attributes.View().Slice(firstValue + vertex * stride, stride));
        }

        const auto first = static_cast<uint32>(firstVertex);
        const uint32 second = placement.IsMirrored() ? 2 : 1;
        for (usize corner = 0; corner < part.indices.Size(); corner += 3) {
            if (!mesh.indices.TryPushBack(first + part.indices[corner]) ||
                !mesh.indices.TryPushBack(first + part.indices[corner + second]) ||
                !mesh.indices.TryPushBack(first + part.indices[corner + 3 - second])) {
                return OutOfMemory();
            }
        }

        return Result<void>::Success();
    }

    Result<void> FillSurface(Span<const Vec3> positions, Span<const float> attributes,
                             Span<const uint32> indices, Span<const uint16> sections,
                             VoxelSurface& surface) const noexcept {
        WorkSource source;
        source.format = dag_.set.format;
        source.positions = positions;
        source.attributes = attributes;
        source.indices = indices;
        source.triangleSections = sections;
        return BuildWorkMesh(source, surface.Mesh());
    }

    // 붙임을 놓인 자리마다 세어 메시의 크기를 구한다.
    void MeasureMesh(const LeafExtent& leaves) noexcept {
        bool empty = leaves.empty;
        dag_.boxMin = leaves.boxMin;
        dag_.boxMax = leaves.boxMax;
        dag_.surfaceArea = leaves.surfaceArea;
        dag_.leafTriangles = leaves.triangleCount;
        for (usize index = 0; index < dag_.attachments.Size(); ++index) {
            const LeafExtent& part = extents_[dag_.attachments[index].part];
            const Placement& placement = placements_[index];
            Vec3 boxMin;
            Vec3 boxMax;
            placement.Box(part.boxMin, part.boxMax, boxMin, boxMax);
            dag_.boxMin =
                empty ? boxMin
                      : Vec3(math::Min(dag_.boxMin.x, boxMin.x), math::Min(dag_.boxMin.y, boxMin.y),
                             math::Min(dag_.boxMin.z, boxMin.z));
            dag_.boxMax =
                empty ? boxMax
                      : Vec3(math::Max(dag_.boxMax.x, boxMax.x), math::Max(dag_.boxMax.y, boxMax.y),
                             math::Max(dag_.boxMax.z, boxMax.z));
            dag_.surfaceArea += part.surfaceArea * placement.AreaScale();
            dag_.leafTriangles += part.triangleCount;
            empty = false;
        }
    }

    const PolyteAssemblyInput& input_;
    Allocator& scratch_;
    PolyteDag& dag_;
    PolyteDagIssue& issue_;
    // 입력의 부품마다의 붙임 수와, 결과의 부품 번호(없으면 NoPart)다.
    Array<uint32> uses_;
    Array<uint32> partNumbers_;
    bool bakes_ = false;
    uint32 sectionCount_ = 0;
    // 결과의 부품마다다.
    Array<VoxelSurface> surfaces_;
    Array<const VoxelSurface*> surfaceList_;
    Array<PartRoots> roots_;
    Array<LeafExtent> extents_;
    // 결과의 붙임마다다.
    Array<Placement> placements_;
    DroppedVoxels dropped_;
};

bool ValidSettings(const PolyteDagInput& input) noexcept {
    const PolyteVoxelSettings& voxels = input.voxels;
    return math::IsFinite(input.maxEdgeLengthFactor) &&
           (!voxels.enabled || (voxels.rayCount != 0 && voxels.rayBackUp >= 0.0f &&
                                math::IsFinite(voxels.rayBackUp) && !input.preserveArea));
}

bool ValidAttachment(const PolyteAttachment& attachment, usize partCount,
                     uint32 boneCount) noexcept {
    if (attachment.part >= partCount || !IsPolyteAttachmentValid(attachment.transform) ||
        attachment.influenceCount > PolyteMaxInfluences ||
        (attachment.influenceCount != 0) != (boneCount != 0)) {
        return false;
    }

    uint32 total = 0;
    for (uint32 index = 0; index < attachment.influenceCount; ++index) {
        const uint32 weight = attachment.weights[index];
        if (weight != 0 && attachment.bones[index] >= boneCount) {
            return false;
        }

        total += weight;
    }

    return total != 0 || attachment.influenceCount == 0;
}

bool ValidAssembly(const PolyteAssemblyInput& input) noexcept {
    const PolyteDagInput& mesh = input.mesh;
    if (!ValidSettings(mesh) || input.attachments.Size() > PolyteMaxAttachments ||
        !ValidSource(mesh.vertices, mesh.indices, mesh.triangleSections, mesh.explicitTangents)) {
        return false;
    }

    for (const PolyteAssemblyPartInput& part : input.parts) {
        if (part.vertices.influencesPerVertex != 0 || part.vertices.boneCount != 0 ||
            !ValidSource(part.vertices, part.indices, part.triangleSections,
                         mesh.explicitTangents)) {
            return false;
        }
    }

    for (const PolyteAttachment& attachment : input.attachments) {
        if (!ValidAttachment(attachment, input.parts.Size(), mesh.vertices.boneCount)) {
            return false;
        }
    }

    return true;
}

struct BuildJob {
    AssemblyBuilder* builder = nullptr;
    ErrorCode error = ErrorCode::None;
};

} // namespace polyte_assembly

} // namespace

Result<void> BuildPolyteAssembly(const PolyteAssemblyInput& input, PolyteDag& out,
                                 PolyteDagIssue* issue) noexcept {
    if (!polyte_assembly::ValidAssembly(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.groups.GetAllocator();
    PolyteDag built(allocator);
    PolyteDagIssue found = PolyteDagIssue::None;
    polyte_assembly::AssemblyBuilder builder(
        input, input.mesh.scratch != nullptr ? *input.mesh.scratch : allocator, built, found);
    polyte_assembly::BuildJob job{&builder};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<polyte_assembly::BuildJob*>(context);
            auto done = run.builder->Run();
            run.error = done ? ErrorCode::None : done.Error();
        },
        &job);
    if (issue != nullptr) {
        *issue = found;
    }

    if (job.error != ErrorCode::None) {
        return Result<void>::Failure(job.error);
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
