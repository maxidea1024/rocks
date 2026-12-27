#include <PolyteBuild/PolyteDag.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Task/ParallelFor.h>

#include "PolyteClusterAppend.h"
#include "PolyteGroupReduction.h"
#include "PolyteSphereMath.h"
#include "PolyteWorkMesh.h"

namespace rocks {

namespace {

namespace polyte_dag_build {

using namespace polyte_build;

// 한 단계에서 cluster가 이 비율(64분의 1)보다 적게 줄면 멈춘 것으로 센다. 이어서 이만큼 멈추면
// 끝낸다. 줄지 않는 부분을 끝없이 다시 시도하지 않게 한다.
constexpr usize StallDivisor = 64;
constexpr uint32 MaxStalledLevels = 2;

constexpr uint32 NoOwner = NumericLimits<uint32>::Max();

Result<void> OutOfMemory() noexcept {
    return Result<void>::Failure(ErrorCode::OutOfMemory);
}

template <class T>
bool AllFinite(Span<const T> values) noexcept {
    const auto* const numbers = reinterpret_cast<const float*>(values.Data());
    for (usize index = 0; index < values.Size() * (sizeof(T) / sizeof(float)); ++index) {
        if (!math::IsFinite(numbers[index])) {
            return false;
        }
    }

    return true;
}

bool ValidInput(const PolyteDagInput& input) noexcept {
    const PolyteSourceVertices& source = input.vertices;
    const usize vertices = source.positions.Size();
    if (vertices >= NoOwner || !math::IsFinite(input.maxEdgeLengthFactor) ||
        source.normals.Size() != vertices || source.texCoordChannels > PolyteMaxTexCoords ||
        source.texCoords.Size() != vertices * source.texCoordChannels ||
        (!source.colors.IsEmpty() && source.colors.Size() != vertices) ||
        source.influencesPerVertex > PolyteMaxInfluences ||
        source.bones.Size() != vertices * source.influencesPerVertex ||
        source.boneWeights.Size() != source.bones.Size() ||
        (source.influencesPerVertex != 0) != (source.boneCount != 0) ||
        source.boneCount > PolyteMaxBones || input.indices.Size() % 3 != 0 ||
        input.indices.Size() >= NoOwner ||
        input.triangleSections.Size() * 3 != input.indices.Size() ||
        (input.explicitTangents &&
         (source.tangents.Size() != vertices || source.binormalSigns.Size() != vertices))) {
        return false;
    }

    for (const uint32 index : input.indices) {
        if (index >= vertices) {
            return false;
        }
    }

    for (usize first = 0; first < source.boneWeights.Size(); first += source.influencesPerVertex) {
        uint32 total = 0;
        for (uint32 index = 0; index < source.influencesPerVertex; ++index) {
            const uint32 weight = source.boneWeights[first + index];
            if (weight != 0 && source.bones[first + index] >= source.boneCount) {
                return false;
            }

            total += weight;
        }

        if (total == 0) {
            return false;
        }
    }

    return AllFinite(source.positions) && AllFinite(source.normals) &&
           AllFinite(source.texCoords) && AllFinite(source.colors) &&
           (!input.explicitTangents ||
            (AllFinite(source.tangents) && AllFinite(source.binormalSigns)));
}

PolyteVertexFormat ChooseFormat(const PolyteDagInput& input) noexcept {
    PolyteVertexFormat format;
    format.tangents = input.explicitTangents;
    format.colors = !input.vertices.colors.IsEmpty();
    format.texCoordChannels = input.vertices.texCoordChannels;
    format.influences = input.vertices.influencesPerVertex;
    return format;
}

// 입력 속성을 정점마다 이어진 배열로 바꾼다.
Result<void> GatherAttributes(const PolyteDagInput& input, const PolyteVertexFormat& format,
                              Array<float>& out) noexcept {
    const PolyteSourceVertices& source = input.vertices;
    const usize vertices = source.positions.Size();
    const usize stride = format.Stride();
    auto items = out.TryAppendUninitialized(vertices * stride);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        float* const values = items.Value().Data() + vertex * stride;
        const Vec3& normal = source.normals[vertex];
        values[PolyteVertexFormat::NormalAt] = normal.x;
        values[PolyteVertexFormat::NormalAt + 1] = normal.y;
        values[PolyteVertexFormat::NormalAt + 2] = normal.z;
        if (format.tangents) {
            const Vec3& tangent = source.tangents[vertex];
            values[PolyteVertexFormat::TangentAt] = tangent.x;
            values[PolyteVertexFormat::TangentAt + 1] = tangent.y;
            values[PolyteVertexFormat::TangentAt + 2] = tangent.z;
            values[PolyteVertexFormat::TangentAt + 3] = source.binormalSigns[vertex];
        }

        if (format.colors) {
            const Vec4& color = source.colors[vertex];
            values[format.ColorAt()] = color.x;
            values[format.ColorAt() + 1] = color.y;
            values[format.ColorAt() + 2] = color.z;
            values[format.ColorAt() + 3] = color.w;
        }

        for (uint32 channel = 0; channel < format.texCoordChannels; ++channel) {
            const Vec2& uv = source.texCoords[channel * vertices + vertex];
            values[format.UvAt(channel)] = uv.x;
            values[format.UvAt(channel) + 1] = uv.y;
        }

        // 쓰지 않는 칸은 본 번호도 0이다. 그래야 같은 영향이 같은 값이다.
        for (uint32 influence = 0; influence < format.influences; ++influence) {
            const usize place = vertex * format.influences + influence;
            const uint16 weight = source.boneWeights[place];
            const uint32 at = format.InfluenceAt(influence);
            values[at] = weight != 0 ? static_cast<float>(source.bones[place]) : 0.0f;
            values[at + 1] = static_cast<float>(weight);
        }
    }

    return Result<void>::Success();
}

// 한 단계의 cluster를 이어 붙인 것이다. 묶기와 잠그기가 함께 쓴다.
struct Level {
    explicit Level(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), clusters(allocator), groups(allocator),
          groupStarts(allocator), children(allocator), locked(allocator), lockStarts(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
    Array<MeshCluster> clusters;
    // cluster마다의 묶음 번호다.
    Array<uint32> groups;
    // 묶음마다 children 안 시작 자리다(묶음 수 + 1개).
    Array<uint32> groupStarts;
    Array<uint32> children;
    // children 차례로 이어 붙인 정점마다의 잠금 표시와 묶음마다의 시작 자리다(묶음 수 + 1개).
    Array<uint8> locked;
    Array<usize> lockStarts;
    uint32 groupCount = 0;
};

class DagBuilder {
public:
    DagBuilder(const PolyteDagInput& input, Allocator& scratch, PolyteDag& out,
               PolyteDagIssue& issue) noexcept
        : input_(input), scratch_(scratch), dag_(out), issue_(issue), pending_(scratch) {
    }

    Result<void> Run() noexcept {
        if (auto built = BuildLeaves(); !built) {
            return built;
        }

        uint32 stalled = 0;
        while (pending_.Size() > 1 && stalled < MaxStalledLevels) {
            const usize before = pending_.Size();
            if (auto reduced = ReduceLevel(); !reduced) {
                return reduced;
            }

            if (pending_.Size() == before) {
                break;
            }

            stalled = before - pending_.Size() < before / StallDivisor ? stalled + 1 : 0;
        }

        return AddRoots();
    }

private:
    Result<void> BuildLeaves() noexcept {
        Array<float> attributes(scratch_);
        dag_.set.format = ChooseFormat(input_);
        dag_.boneCount = input_.vertices.boneCount;
        if (auto gathered = GatherAttributes(input_, dag_.set.format, attributes); !gathered) {
            return gathered;
        }

        WorkSource source;
        source.format = dag_.set.format;
        source.positions = input_.vertices.positions;
        source.attributes = attributes.View();
        source.indices = input_.indices;
        source.triangleSections = input_.triangleSections;
        WorkMesh work(scratch_);
        if (auto built = BuildWorkMesh(source, work); !built) {
            return built;
        }

        MeshClusterList list(scratch_);
        if (auto built = BuildMeshClusters(work.positions.View(), work.indices.View(),
                                           PolyteClusterLimits(), list);
            !built) {
            return built;
        }

        if (auto appended = AppendPolyteClusters(work, list, dag_.set, issue_); !appended) {
            return appended;
        }

        dag_.leafTriangles = work.TriangleCount();
        for (const uint16 section : input_.triangleSections) {
            sectionCount_ = math::Max(sectionCount_, uint32{section} + 1);
        }

        for (uint32 index = 0; index < dag_.set.clusters.Size(); ++index) {
            const PolyteCluster& cluster = dag_.set.clusters[index];
            dag_.surfaceArea += static_cast<double>(cluster.surfaceArea);
            const bool first = index == 0;
            dag_.boxMin = first ? cluster.boxMin
                                : Vec3(math::Min(dag_.boxMin.x, cluster.boxMin.x),
                                       math::Min(dag_.boxMin.y, cluster.boxMin.y),
                                       math::Min(dag_.boxMin.z, cluster.boxMin.z));
            dag_.boxMax = first ? cluster.boxMax
                                : Vec3(math::Max(dag_.boxMax.x, cluster.boxMax.x),
                                       math::Max(dag_.boxMax.y, cluster.boxMax.y),
                                       math::Max(dag_.boxMax.z, cluster.boxMax.z));
            if (!pending_.TryPushBack(index)) {
                return OutOfMemory();
            }
        }

        return Result<void>::Success();
    }

    // pending_의 정점과 삼각형을 이어 붙인다.
    Result<void> GatherLevel(Level& level) noexcept {
        for (const uint32 index : pending_) {
            const PolyteCluster& cluster = dag_.set.clusters[index];
            const auto firstVertex = static_cast<uint32>(level.positions.Size());
            MeshCluster item;
            item.firstTriangle = static_cast<uint32>(level.indices.Size() / 3);
            item.triangleCount = cluster.triangleCount;
            item.vertexCount = cluster.vertexCount;
            if (!level.clusters.TryPushBack(item) ||
                !level.positions.TryAppend(dag_.set.Positions(cluster)) ||
                !level.indices.TryEnsureCapacity(level.indices.Size() +
                                                 static_cast<usize>(cluster.triangleCount) * 3)) {
                return OutOfMemory();
            }

            for (const uint8 vertex : dag_.set.Triangles(cluster)) {
                (void)level.indices.TryPushBack(firstVertex + vertex);
            }
        }

        return Result<void>::Success();
    }

    Result<void> GroupLevel(Level& level) noexcept {
        const usize count = pending_.Size();
        if (auto filled = FillArray(level.groups, count, uint32{0}); !filled) {
            return filled;
        }

        level.groupCount = 1;
        if (count > PolyteGroupMaxClusters) {
            auto grouped = PartitionMeshClusters(level.positions.View(), level.indices.View(),
                                                 level.clusters.View(), PolyteGroupTargetClusters,
                                                 level.groups.View());
            if (!grouped) {
                return Result<void>::Failure(grouped.Error());
            }

            level.groupCount = grouped.Value();
        }

        Array<uint32> next(scratch_);
        if (!FillArray(level.groupStarts, usize{level.groupCount} + 1, uint32{0}) ||
            !FillArray(level.children, count, uint32{0})) {
            return OutOfMemory();
        }

        for (const uint32 group : level.groups) {
            ++level.groupStarts[usize{group} + 1];
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            level.groupStarts[usize{group} + 1] += level.groupStarts[group];
        }

        if (!next.TryAppend(level.groupStarts.View())) {
            return OutOfMemory();
        }

        for (usize at = 0; at < count; ++at) {
            level.children[next[level.groups[at]]++] = static_cast<uint32>(at);
        }

        return Result<void>::Success();
    }

    // 다른 묶음과 함께 쓰는 위치를 잠근다.
    Result<void> LockBorders(Level& level) noexcept {
        const usize vertices = level.positions.Size();
        Array<uint32> owners(scratch_);
        Array<uint32> firstGroup(scratch_);
        Array<uint8> shared(scratch_);
        Array<usize> starts(scratch_);
        if (!FillArray(owners, vertices, NoOwner) || !FillArray(firstGroup, vertices, NoOwner) ||
            !FillArray(shared, vertices, uint8{0}) || !level.locked.TryReserve(vertices) ||
            !level.lockStarts.TryReserve(usize{level.groupCount} + 1) ||
            !starts.TryReserve(level.clusters.Size())) {
            return OutOfMemory();
        }

        if (auto found = FindSharedPositions(level.positions.View(), owners.View()); !found) {
            return found;
        }

        usize vertex = 0;
        for (usize at = 0; at < level.clusters.Size(); ++at) {
            (void)starts.TryPushBack(vertex);
            const uint32 group = level.groups[at];
            for (uint32 index = 0; index < level.clusters[at].vertexCount; ++index, ++vertex) {
                const uint32 owner = owners[vertex];
                shared[owner] |= firstGroup[owner] != NoOwner && firstGroup[owner] != group ? 1 : 0;
                firstGroup[owner] = group;
            }
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            (void)level.lockStarts.TryPushBack(level.locked.Size());
            for (uint32 at = level.groupStarts[group]; at < level.groupStarts[group + 1]; ++at) {
                const uint32 child = level.children[at];
                for (uint32 index = 0; index < level.clusters[child].vertexCount; ++index) {
                    (void)level.locked.TryPushBack(shared[owners[starts[child] + index]]);
                }
            }
        }

        (void)level.lockStarts.TryPushBack(level.locked.Size());
        return Result<void>::Success();
    }

    // 묶음마다 줄인다. 결과는 묶음 차례로 놓인다.
    Result<void> ReduceGroups(const Level& level, Array<GroupReduction>& results) noexcept {
        if (!results.TryReserve(level.groupCount)) {
            return OutOfMemory();
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            (void)results.TryEmplaceBack(scratch_);
        }

        struct Batch {
            DagBuilder* builder = nullptr;
            const Level* level = nullptr;
            Span<GroupReduction> results;
            usize begin = 0;
            usize end = 0;
            ErrorCode error = ErrorCode::None;
        };

        const auto reduce = [&](usize begin, usize end) noexcept -> ErrorCode {
            Batch batch{this, &level, results.View(), begin, end};
            platform::RunWithDeterministicFloatingPoint(
                [](void* context) noexcept {
                    Batch& job = *static_cast<Batch*>(context);
                    for (usize group = job.begin; group < job.end; ++group) {
                        if (auto done =
                                job.builder->ReduceOne(*job.level, group, job.results[group]);
                            !done) {
                            job.error = done.Error();
                            return;
                        }
                    }
                },
                &batch);
            return batch.error;
        };
        if (input_.scheduler != nullptr) {
            return ParallelFor(*input_.scheduler, scratch_, level.groupCount, reduce);
        }

        const ErrorCode error = reduce(0, level.groupCount);
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    Result<void> ReduceOne(const Level& level, usize group, GroupReduction& out) noexcept {
        uint32 children[PolyteGroupMaxClusters] = {};
        const uint32 first = level.groupStarts[group];
        const uint32 count = level.groupStarts[group + 1] - first;
        if (count > PolyteGroupMaxClusters) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        for (uint32 index = 0; index < count; ++index) {
            children[index] = pending_[level.children[first + index]];
        }

        GroupReductionInput reduction;
        reduction.set = &dag_.set;
        reduction.children = Span<const uint32>(children, count);
        reduction.locked = level.locked.View().Slice(
            level.lockStarts[group], level.lockStarts[group + 1] - level.lockStarts[group]);
        reduction.sectionCount = sectionCount_;
        reduction.lerpUvs = input_.lerpUvs;
        reduction.preserveArea = input_.preserveArea;
        reduction.maxEdgeLengthFactor = input_.maxEdgeLengthFactor;
        return ReducePolyteGroup(reduction, out);
    }

    // 묶음을 더하고 자식에 번호를 준다. 부모 자리는 호출자가 채운다.
    Result<PolyteClusterGroup*> AddGroup(Span<const uint32> children) noexcept {
        PolyteSphere spheres[PolyteGroupMaxClusters];
        PolyteSphere lodSpheres[PolyteGroupMaxClusters];
        PolyteClusterGroup group;
        group.firstChild = static_cast<uint32>(dag_.groupClusters.Size());
        group.childCount = static_cast<uint32>(children.Size());
        const auto number = static_cast<uint32>(dag_.groups.Size());
        for (usize index = 0; index < children.Size(); ++index) {
            PolyteCluster& child = dag_.set.clusters[children[index]];
            child.group = number;
            spheres[index] = child.sphere;
            lodSpheres[index] = child.lodSphere;
            group.parentLodError = math::Max(group.parentLodError, child.lodError);
            group.level = math::Max(group.level, child.level);
        }

        group.sphere = EncloseSpheres(Span<const PolyteSphere>(spheres, children.Size()));
        group.lodSphere = EncloseSpheres(Span<const PolyteSphere>(lodSpheres, children.Size()));
        if (!dag_.groupClusters.TryAppend(children)) {
            return Result<PolyteClusterGroup*>::Failure(ErrorCode::OutOfMemory);
        }

        return dag_.groups.TryEmplaceBack(group);
    }

    Result<void> ReduceLevel() noexcept {
        Level level(scratch_);
        if (auto gathered = GatherLevel(level); !gathered) {
            return gathered;
        }

        if (auto grouped = GroupLevel(level); !grouped) {
            return grouped;
        }

        if (auto lockedBorders = LockBorders(level); !lockedBorders) {
            return lockedBorders;
        }

        Array<GroupReduction> results(scratch_);
        auto reduced = ReduceGroups(level, results);
        for (const GroupReduction& result : results) {
            issue_ = issue_ == PolyteDagIssue::None ? result.issue : issue_;
        }

        if (!reduced) {
            return reduced;
        }

        Array<uint32> next(scratch_);
        for (uint32 group = 0; group < level.groupCount; ++group) {
            uint32 children[PolyteGroupMaxClusters] = {};
            const uint32 first = level.groupStarts[group];
            const uint32 count = level.groupStarts[group + 1] - first;
            for (uint32 index = 0; index < count; ++index) {
                children[index] = pending_[level.children[first + index]];
            }

            const GroupReduction& result = results[group];
            const Span<const uint32> childList(children, count);
            if (!result.reduced) {
                // 줄지 않은 cluster는 다음 단계에서 다른 이웃과 다시 묶는다.
                if (!next.TryAppend(childList)) {
                    return OutOfMemory();
                }

                continue;
            }

            if (auto added = AddParents(childList, result, next); !added) {
                return added;
            }
        }

        pending_ = Move(next);
        return Result<void>::Success();
    }

    Result<void> AddParents(Span<const uint32> children, const GroupReduction& result,
                            Array<uint32>& next) noexcept {
        auto added = AddGroup(children);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        PolyteClusterGroup& group = *added.Value();
        group.parentLodError = math::Max(group.parentLodError, result.error);
        group.firstParent = static_cast<uint32>(dag_.set.clusters.Size());
        group.parentCount = static_cast<uint32>(result.parents.clusters.Size());
        if (auto appended = AppendClusterSet(result.parents, dag_.set); !appended) {
            return appended;
        }

        for (uint32 index = 0; index < group.parentCount; ++index) {
            PolyteCluster& parent = dag_.set.clusters[group.firstParent + index];
            parent.lodSphere = group.lodSphere;
            parent.lodError = group.parentLodError;
            parent.level = group.level + 1;
            parent.generatingGroup = static_cast<uint32>(dag_.groups.Size() - 1);
            if (!next.TryPushBack(group.firstParent + index)) {
                return OutOfMemory();
            }
        }

        return Result<void>::Success();
    }

    // 남은 cluster를 루트로 삼는다.
    Result<void> AddRoots() noexcept {
        dag_.rootClusters = static_cast<uint32>(pending_.Size());
        if (pending_.IsEmpty()) {
            return Result<void>::Success();
        }

        Level level(scratch_);
        if (auto gathered = GatherLevel(level); !gathered) {
            return gathered;
        }

        if (auto grouped = GroupLevel(level); !grouped) {
            return grouped;
        }

        for (uint32 number = 0; number < level.groupCount; ++number) {
            uint32 children[PolyteGroupMaxClusters] = {};
            const uint32 first = level.groupStarts[number];
            const uint32 count = level.groupStarts[number + 1] - first;
            if (count > PolyteGroupMaxClusters) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            for (uint32 index = 0; index < count; ++index) {
                children[index] = pending_[level.children[first + index]];
            }

            auto added = AddGroup(Span<const uint32>(children, count));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            added.Value()->parentLodError = PolyteRootError;
            added.Value()->root = true;
        }

        return Result<void>::Success();
    }

    const PolyteDagInput& input_;
    Allocator& scratch_;
    PolyteDag& dag_;
    PolyteDagIssue& issue_;
    // 아직 묶이지 않은 cluster 번호다.
    Array<uint32> pending_;
    uint32 sectionCount_ = 0;
};

struct BuildJob {
    DagBuilder* builder = nullptr;
    ErrorCode error = ErrorCode::None;
};

} // namespace polyte_dag_build

} // namespace

Result<void> BuildPolyteDag(const PolyteDagInput& input, PolyteDag& out,
                            PolyteDagIssue* issue) noexcept {
    if (!polyte_dag_build::ValidInput(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.groups.GetAllocator();
    PolyteDag built(allocator);
    PolyteDagIssue found = PolyteDagIssue::None;
    polyte_dag_build::DagBuilder builder(
        input, input.scratch != nullptr ? *input.scratch : allocator, built, found);
    polyte_dag_build::BuildJob job{&builder};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<polyte_dag_build::BuildJob*>(context);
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
