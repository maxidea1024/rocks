#include "PolyteMergedReduction.h"

#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_merged_reduction {

// 속성 가중치다(UE Cluster.cpp). UE의 속성 오차도 그 부분의 크기에 비례하므로 값을 그대로 쓴다.
constexpr float NormalWeight = 1.0f;
constexpr float TangentWeight = 0.0625f;
constexpr float TangentSignWeight = 0.5f;
constexpr float ColorWeight = 0.0625f;
constexpr float UvWeightDivisor = 128.0f;
constexpr float MinTriangleUvSize = 1.0f / 1024.0f;

// 이음매를 지킨 축소의 오차는 넘은 축소의 이 배수까지, 또는 묶음 크기의 이 비율까지 받는다.
constexpr float UvSeamErrorScale = 2.0f;
constexpr float UvSeamErrorFloor = 1.0e-4f;

static_assert(PolyteVertexFormat{true, true, PolyteMaxTexCoords}.AttributeCount() <=
              MeshSimplifyMaxAttributes);

void NormalizeAt(float* values) noexcept {
    const Vec3 value(values[0], values[1], values[2]);
    const float length = value.Length();
    if (length > 0.0f) {
        values[0] = value.x / length;
        values[1] = value.y / length;
        values[2] = value.z / length;
    }
}

} // namespace polyte_merged_reduction

} // namespace

Result<void> MergePolyteClusters(const PolyteClusterSet& set, Span<const uint32> clusters,
                                 Span<const uint8> locked, WorkMesh& work) noexcept {
    Allocator& allocator = work.positions.GetAllocator();
    Array<Vec3> positions(allocator);
    Array<float> attributes(allocator);
    Array<uint32> indices(allocator);
    Array<uint16> sections(allocator);
    for (const uint32 number : clusters) {
        const PolyteCluster& cluster = set.clusters[number];
        const auto first = static_cast<uint32>(positions.Size());
        if (!positions.TryAppend(set.Positions(cluster)) ||
            !attributes.TryAppend(set.Attributes(cluster)) ||
            !sections.TryAppend(set.TriangleSections(cluster)) ||
            !indices.TryEnsureCapacity(indices.Size() +
                                       static_cast<usize>(cluster.triangleCount) * 3)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const uint8 vertex : set.Triangles(cluster)) {
            (void)indices.TryPushBack(first + vertex);
        }
    }

    WorkSource source;
    source.format = set.format;
    source.positions = positions.View();
    source.attributes = attributes.View();
    source.locked = locked;
    source.indices = indices.View();
    source.triangleSections = sections.View();
    source.splitMirroredUvs = true;
    return BuildWorkMesh(source, work);
}

ReductionWeights ChooseReductionWeights(const WorkMesh& work, bool lerpUvs) noexcept {
    using namespace polyte_merged_reduction;
    const PolyteVertexFormat& format = work.format;
    const usize stride = format.Stride();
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
    ReductionWeights weights;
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

bool AcceptsUvSeams(const WorkMesh& work, float keptError, float crossedError) noexcept {
    using namespace polyte_merged_reduction;
    if (work.positions.IsEmpty()) {
        return false;
    }

    Vec3 low = work.positions[0];
    Vec3 high = low;
    for (const Vec3& position : work.positions) {
        low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                   math::Min(low.z, position.z));
        high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                    math::Max(high.z, position.z));
    }

    const Vec3 size = high - low;
    const float extent = math::Max(size.x, math::Max(size.y, size.z));
    return keptError <= math::Max(crossedError * UvSeamErrorScale, extent * UvSeamErrorFloor);
}

void CorrectReducedAttributes(const WorkMesh& work, Span<float> attributes) noexcept {
    using namespace polyte_merged_reduction;
    const PolyteVertexFormat& format = work.format;
    const usize stride = format.Stride();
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

} // namespace rocks::polyte_build
