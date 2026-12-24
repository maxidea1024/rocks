#include "PolyteGroupReduction.h"

#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshSimplify.h>

#include "PolyteAreaKeeping.h"
#include "PolyteClusterAppend.h"
#include "PolyteWorkMesh.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_group_reduction {

// 부모 하나에 넣을 삼각형 목표다. 나눈 수가 부모 수를 넘으면 낮추고, 하한에 닿으면 그만둔다.
constexpr uint32 TargetTriangles = PolyteClusterMaxTriangles - 2;
constexpr uint32 MinTargetTriangles = PolyteClusterMaxTriangles / 2;
constexpr uint32 TargetStep = 2;

// 부모 수가 자식의 이 비율(4분의 3) 이하면 목표 수가 아니어도 더 거친 방법을 쓰지 않는다.
constexpr uint32 GoodEnoughNumerator = 3;
constexpr uint32 GoodEnoughDenominator = 4;

// 위상을 보지 않는 축소의 오차는 실제보다 작게 나오므로 키운다.
constexpr float IgnoredTopologyErrorScale = 2.0f;

// 속성 가중치다(UE Cluster.cpp). UE의 속성 오차도 그 부분의 크기에 비례하므로 값을 그대로 쓴다.
constexpr float NormalWeight = 1.0f;
constexpr float TangentWeight = 0.0625f;
constexpr float TangentSignWeight = 0.5f;
constexpr float ColorWeight = 0.0625f;
constexpr float UvWeightDivisor = 128.0f;
constexpr float MinTriangleUvSize = 1.0f / 1024.0f;

static_assert(PolyteVertexFormat{true, true, PolyteMaxTexCoords}.AttributeCount() <=
              MeshSimplifyMaxAttributes);

struct Weights {
    float values[MeshSimplifyMaxAttributes] = {};
};

// 줄이고 나눈 한 번의 결과다.
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator), clusters(allocator) {
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    MeshClusterList clusters;
    float error = 0.0f;
};

uint32 TriangleCount(const Attempt& attempt) noexcept {
    return static_cast<uint32>(attempt.indices.Size() / 3);
}

uint32 ClusterCount(const Attempt& attempt) noexcept {
    return static_cast<uint32>(attempt.clusters.clusters.Size());
}

// 자식을 한 메시로 모은다.
Result<void> MergeChildren(const GroupReductionInput& input, WorkMesh& work) noexcept {
    Allocator& allocator = work.positions.GetAllocator();
    Array<Vec3> positions(allocator);
    Array<float> attributes(allocator);
    Array<uint32> indices(allocator);
    Array<uint16> sections(allocator);
    for (const uint32 child : input.children) {
        const PolyteCluster& cluster = input.set->clusters[child];
        const auto first = static_cast<uint32>(positions.Size());
        if (!positions.TryAppend(input.set->Positions(cluster)) ||
            !attributes.TryAppend(input.set->Attributes(cluster)) ||
            !sections.TryAppend(input.set->TriangleSections(cluster)) ||
            !indices.TryEnsureCapacity(indices.Size() +
                                       static_cast<usize>(cluster.triangleCount) * 3)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const uint8 vertex : input.set->Triangles(cluster)) {
            (void)indices.TryPushBack(first + vertex);
        }
    }

    WorkSource source;
    source.format = input.set->format;
    source.positions = positions.View();
    source.attributes = attributes.View();
    source.locked = input.locked;
    source.indices = indices.View();
    source.triangleSections = sections.View();
    source.splitMirroredUvs = true;
    return BuildWorkMesh(source, work);
}

Weights ChooseWeights(const WorkMesh& work, bool lerpUvs) noexcept {
    const PolyteVertexFormat& format = work.format;
    const usize stride = format.AttributeCount();
    double uvAreas[PolyteMaxTexCoords] = {};
    for (usize first = 0; first < work.indices.Size(); first += 3) {
        const uint32 a = work.indices[first];
        const uint32 b = work.indices[first + 1];
        const uint32 c = work.indices[first + 2];
        for (uint32 channel = 0; channel < format.texCoordChannels; ++channel) {
            const uint32 at = format.UvAt(channel);
            const float* const uvA = &work.attributes[a * stride + at];
            const float* const uvB = &work.attributes[b * stride + at];
            const float* const uvC = &work.attributes[c * stride + at];
            const float twice =
                (uvB[0] - uvA[0]) * (uvC[1] - uvA[1]) - (uvB[1] - uvA[1]) * (uvC[0] - uvA[0]);
            uvAreas[channel] += static_cast<double>(math::Abs(twice) * 0.5f);
        }
    }

    const double triangles = work.TriangleCount();
    Weights weights;
    for (uint32 index = 0; index < PolyteVertexFormat::NormalValues; ++index) {
        weights.values[PolyteVertexFormat::NormalAt + index] = NormalWeight;
    }

    if (format.tangents) {
        for (uint32 index = 0; index < PolyteVertexFormat::TangentValues; ++index) {
            weights.values[PolyteVertexFormat::TangentAt + index] = TangentWeight;
        }

        weights.values[PolyteVertexFormat::TangentAt + PolyteVertexFormat::TangentValues - 1] =
            TangentSignWeight;
    }

    if (format.colors) {
        for (uint32 index = 0; index < PolyteVertexFormat::ColorValues; ++index) {
            weights.values[format.ColorAt() + index] = ColorWeight;
        }
    }

    // 가중치가 0이면 남은 정점이 원래 값을 그대로 가진다.
    for (uint32 channel = 0; channel < format.texCoordChannels && lerpUvs; ++channel) {
        const float uvSize = math::Max(static_cast<float>(math::Sqrt(uvAreas[channel] / triangles)),
                                       MinTriangleUvSize);
        weights.values[format.UvAt(channel)] = 1.0f / (UvWeightDivisor * uvSize);
        weights.values[format.UvAt(channel) + 1] = 1.0f / (UvWeightDivisor * uvSize);
    }

    return weights;
}

Result<void> CopyWork(const WorkMesh& work, Attempt& out) noexcept {
    out.positions.Clear();
    out.attributes.Clear();
    out.indices.Clear();
    out.error = 0.0f;
    if (!out.positions.TryAppend(work.positions.View()) ||
        !out.attributes.TryAppend(work.attributes.View()) ||
        !out.indices.TryAppend(work.indices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// work를 target개까지 줄여 cluster로 나눈다.
Result<void> ReduceAndSplit(const WorkMesh& work, const Weights& weights, uint32 target,
                            MeshSimplifyMode mode, Attempt& out) noexcept {
    if (auto copied = CopyWork(work, out); !copied) {
        return copied;
    }

    if (target < work.TriangleCount()) {
        MeshSimplifyInput input;
        input.positions = out.positions.View();
        input.attributes = out.attributes.View();
        input.attributeWeights = Span<const float>(weights.values, work.format.AttributeCount());
        input.vertexFlags = work.flags.View();
        input.indices = out.indices.View();
        input.targetTriangles = target;
        input.mode = mode;
        auto reduced = SimplifyMesh(input);
        if (!reduced) {
            return Result<void>::Failure(reduced.Error());
        }

        out.error = reduced.Value().error;
        if (mode == MeshSimplifyMode::IgnoreTopology) {
            out.error *= IgnoredTopologyErrorScale;
        }

        if (auto resized =
                out.indices.TryResize(static_cast<usize>(reduced.Value().triangleCount) * 3);
            !resized) {
            return resized;
        }
    }

    return BuildMeshClusters(out.positions.View(), out.indices.View(), PolyteClusterLimits(),
                             out.clusters);
}

bool IsBetter(const Attempt& candidate, const Attempt& best) noexcept {
    return ClusterCount(candidate) != 0 &&
           (ClusterCount(best) == 0 || ClusterCount(candidate) < ClusterCount(best));
}

// 부모가 parentCount개 이하가 될 때까지 목표를 낮춰 가며 줄인다. best에는 cluster가 가장 적은
// 결과가 남는다(하나도 쓸 수 없으면 비어 있다).
Result<void> ReduceToCount(const WorkMesh& work, const Weights& weights, uint32 parentCount,
                           MeshSimplifyMode mode, Attempt& best) noexcept {
    Allocator& allocator = work.positions.GetAllocator();
    uint32 target = parentCount * TargetTriangles;
    while (target >= parentCount * MinTargetTriangles) {
        Attempt attempt(allocator);
        if (auto done = ReduceAndSplit(work, weights, target, mode, attempt); !done) {
            return done;
        }

        const uint32 triangles = TriangleCount(attempt);
        const uint32 clusters = ClusterCount(attempt);
        if (IsBetter(attempt, best)) {
            best = Move(attempt);
        }

        // 더 줄지 않으면 목표를 낮춰도 같다.
        if (clusters <= parentCount || triangles > target) {
            break;
        }

        const auto scaled =
            static_cast<uint32>(static_cast<uint64>(target) * parentCount / clusters);
        target = math::Min(target - parentCount * TargetStep, scaled);
    }

    return Result<void>::Success();
}

Result<void> ReduceMerged(const WorkMesh& work, const Weights& weights, uint32 childCount,
                          uint32 parentCount, Attempt& best) noexcept {
    // KeepSeams는 쓰지 않는다: 셋 넘게 나뉜 정점을 전혀 접지 못해 나머지 부분이 지나치게
    // 거칠어진다.
    constexpr MeshSimplifyMode Modes[] = {MeshSimplifyMode::CrossSeams,
                                          MeshSimplifyMode::IgnoreTopology};
    for (const MeshSimplifyMode mode : Modes) {
        if (auto done = ReduceToCount(work, weights, parentCount, mode, best); !done) {
            return done;
        }

        const uint32 clusters = ClusterCount(best);
        if (clusters != 0 && (clusters <= parentCount || clusters * GoodEnoughDenominator <=
                                                             childCount * GoodEnoughNumerator)) {
            break;
        }
    }

    return Result<void>::Success();
}

void NormalizeAt(float* values) noexcept {
    const Vec3 value(values[0], values[1], values[2]);
    const float length = value.Length();
    if (length > 0.0f) {
        values[0] = value.x / length;
        values[1] = value.y / length;
        values[2] = value.z / length;
    }
}

// 축소가 섞은 속성을 다시 바른 값으로 고친다(UE CorrectAttributes). 잠근 정점은 그대로다.
void CorrectAttributes(const WorkMesh& work, Span<float> attributes) noexcept {
    const PolyteVertexFormat& format = work.format;
    const usize stride = format.AttributeCount();
    for (uint32 vertex = 0; vertex < work.VertexCount(); ++vertex) {
        if ((work.flags[vertex] & MeshSimplifyVertexLocked) != 0) {
            continue;
        }

        float* const values = &attributes[vertex * stride];
        float* const normal = values + PolyteVertexFormat::NormalAt;
        NormalizeAt(normal);
        if (format.tangents) {
            float* const tangent = values + PolyteVertexFormat::TangentAt;
            const float along =
                tangent[0] * normal[0] + tangent[1] * normal[1] + tangent[2] * normal[2];
            for (uint32 axis = 0; axis < 3; ++axis) {
                tangent[axis] -= along * normal[axis];
            }

            NormalizeAt(tangent);
            tangent[3] = tangent[3] < 0.0f ? -1.0f : 1.0f;
        }

        for (uint32 index = 0; index < PolyteVertexFormat::ColorValues && format.colors; ++index) {
            float& value = values[format.ColorAt() + index];
            value = math::Min(math::Max(value, 0.0f), 1.0f);
        }
    }
}

} // namespace polyte_group_reduction

} // namespace

Result<void> ReducePolyteGroup(const GroupReductionInput& input, GroupReduction& out) noexcept {
    using namespace polyte_group_reduction;
    Allocator& allocator = out.parents.clusters.GetAllocator();
    out.parents.format = input.set->format;
    WorkMesh work(allocator);
    if (auto merged = MergeChildren(input, work); !merged) {
        return merged;
    }

    const auto childCount = static_cast<uint32>(input.children.Size());
    const uint32 parentCount = (work.TriangleCount() + 2 * PolyteClusterMaxTriangles - 1) /
                               (2 * PolyteClusterMaxTriangles);
    if (parentCount == 0 || parentCount >= childCount) {
        return Result<void>::Success();
    }

    const Weights weights = ChooseWeights(work, input.lerpUvs);
    Attempt best(allocator);
    if (auto done = ReduceMerged(work, weights, childCount, parentCount, best); !done) {
        return done;
    }

    if (ClusterCount(best) == 0 || ClusterCount(best) >= childCount) {
        return Result<void>::Success();
    }

    if (input.preserveArea) {
        Array<double> areas(allocator);
        if (auto filled = FillArray(areas, input.sectionCount, 0.0); !filled) {
            return filled;
        }

        AddSectionAreas(work, work.positions.View(), work.indices.View(), areas.View());
        if (auto widened =
                WidenOpenBorders(work, areas.View(), best.positions.View(), best.indices.View());
            !widened) {
            return widened;
        }
    }

    CorrectAttributes(work, best.attributes.View());
    work.positions = Move(best.positions);
    work.attributes = Move(best.attributes);
    if (auto appended = AppendPolyteClusters(work, best.clusters, out.parents, out.issue);
        !appended) {
        return appended;
    }

    out.error = best.error;
    for (const PolyteCluster& parent : out.parents.clusters) {
        if (input.maxEdgeLengthFactor > 0.0f) {
            out.error = math::Max(out.error, parent.edgeLength / input.maxEdgeLengthFactor);
        }
    }

    out.reduced = true;
    return Result<void>::Success();
}

} // namespace rocks::polyte_build
