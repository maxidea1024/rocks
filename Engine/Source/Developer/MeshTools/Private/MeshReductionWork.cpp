#include "MeshReductionWork.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <MeshReduction/MeshVertexOrder.h>

#include "MeshBuildInternal.h"

// 정적·스킨 메시 LOD 축소의 공용 부분이다(Docs/Design/MeshAnimationAssets 5.7.1·6.8.1절, UE
// QuadricMeshReduction.cpp ReduceMeshDescription·SkeletalMeshReductionPlugin.cpp SimplifyMesh).
namespace rocks::mesh_reduction {

namespace {

// 속성 배열의 자리다(정점마다 이 차례로 놓는다). UV는 색이 있으면 색 뒤, 없으면 색 자리부터다.
constexpr uint32 NormalAt = 0;
constexpr uint32 TangentAt = 3;
constexpr uint32 BinormalAt = 6;
constexpr uint32 ColorAt = 9;
constexpr uint32 ColorValues = 4;
constexpr uint32 UvValues = 2;
static_assert(ColorAt + ColorValues + UvValues * MeshMaxTexCoords <= MeshSimplifyMaxAttributes);

// 속성 가중치다(UE — 값 1의 차이를 몇 cm로 볼지). 축소기의 가중치는 접히는 부분 크기의 배수이므로
// 목표 삼각형 수에서 한 정점 둘레의 크기로 나눠 넘긴다.
constexpr float NormalWeight = 16.0f;
constexpr float TangentWeight = 0.1f;
constexpr float ColorWeight = 0.1f;
constexpr float UvWeight = 0.5f;

// 색이 같다고 보는 성분별 거리다(UE FLinearColor::Equals의 기본값).
constexpr float ColorsSameThreshold = 1.e-4f;

// 정점 하나 둘레의 삼각형 수다.
constexpr double PatchTriangles = 6.0;

// 정점 목표를 맞추는 시도 수다. 축소기는 삼각형 수로만 멈추므로 삼각형 목표를 낮춰 가며 다시 한다.
constexpr uint32 MaxVertexTargetTries = 8;

float AxisValue(const Vec3& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

// 정점마다 위치를 빌려 올 정점을 고른다. threshold가 0이면 위치가 같은 첫 정점, 아니면 축마다
// threshold 안에 있는 정점 가운데 차례가 앞선 것이다(UE BuildWeldedVertexIDRemap — Rocks는 z 대신
// 가장 긴 축으로 정렬해 바닥처럼 납작한 메시에서도 견줄 정점이 적다).
Result<void> FindPositionOwners(Span<const Vec3> positions, float threshold,
                                Array<uint32>& owners) noexcept {
    if (auto filled = Fill(owners, positions.Size(), NoVertex); !filled) {
        return filled;
    }

    if (threshold <= 0.0f || positions.IsEmpty()) {
        return FindSharedPositions(positions, owners.View());
    }

    Vec3 low = positions[0];
    Vec3 high = positions[0];
    for (const Vec3& position : positions) {
        low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                   math::Min(low.z, position.z));
        high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                    math::Max(high.z, position.z));
    }

    const Vec3 extent(high.x - low.x, high.y - low.y, high.z - low.z);
    uint32 axis = extent.y > extent.x ? 1 : 0;
    axis = extent.z > AxisValue(extent, axis) ? 2 : axis;
    Array<uint32> order(owners.GetAllocator());
    if (auto reserved = order.TryReserve(positions.Size()); !reserved) {
        return reserved;
    }

    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        (void)order.TryPushBack(static_cast<uint32>(vertex));
    }

    algo::Sort(order.View(), [positions, axis](uint32 a, uint32 b) noexcept {
        const float left = AxisValue(positions[a], axis);
        const float right = AxisValue(positions[b], axis);
        return left < right || (left == right && a < b);
    });
    for (usize first = 0; first < order.Size(); ++first) {
        const uint32 owner = order[first];
        if (owners[owner] != NoVertex) {
            continue;
        }

        owners[owner] = owner;
        const Vec3& position = positions[owner];
        for (usize next = first + 1; next < order.Size(); ++next) {
            const uint32 other = order[next];
            if (AxisValue(positions[other], axis) - AxisValue(position, axis) > threshold) {
                break;
            }

            if (owners[other] == NoVertex &&
                mesh_build::PointsEqual(positions[other], position, threshold)) {
                owners[other] = owner;
            }
        }
    }

    return Result<void>::Success();
}

void PutVector(Span<float> values, uint32 at, const Vec3& value) noexcept {
    values[at] = value.x;
    values[at + 1] = value.y;
    values[at + 2] = value.z;
}

Vec3 GetVector(Span<const float> values, uint32 at) noexcept {
    return Vec3(values[at], values[at + 1], values[at + 2]);
}

uint32 UvAt(const StaticMeshBuildResult& base) noexcept {
    return base.colors.IsEmpty() ? ColorAt : ColorAt + ColorValues;
}

// base 정점 하나의 속성을 values에 쓴다.
void ReadAttributes(const StaticMeshBuildResult& base, uint32 vertex, Span<float> values) noexcept {
    const Vec3& normal = base.normals[vertex];
    const Vec3& tangent = base.tangents[vertex];
    const Vec3 binormal = mesh_build::SafeNormal(Cross(normal, tangent));
    const float sign = base.binormalSigns[vertex];
    PutVector(values, NormalAt, normal);
    PutVector(values, TangentAt, tangent);
    PutVector(values, BinormalAt, Vec3(binormal.x * sign, binormal.y * sign, binormal.z * sign));
    if (!base.colors.IsEmpty()) {
        const Vec4& color = base.colors[vertex];
        values[ColorAt] = color.x;
        values[ColorAt + 1] = color.y;
        values[ColorAt + 2] = color.z;
        values[ColorAt + 3] = color.w;
    }

    const uint32 uvAt = UvAt(base);
    for (uint32 channel = 0; channel < base.texCoordChannels; ++channel) {
        const Vec2& uv = base.texCoords[static_cast<usize>(channel) * base.VertexCount() + vertex];
        values[uvAt + channel * UvValues] = uv.x;
        values[uvAt + channel * UvValues + 1] = uv.y;
    }
}

bool SameValues(Span<const float> a, Span<const float> b, uint32 first, uint32 count,
                float threshold) noexcept {
    for (uint32 index = first; index < first + count; ++index) {
        if (!(math::Abs(a[index] - b[index]) <= threshold)) {
            return false;
        }
    }

    return true;
}

// 위치가 같은 두 정점을 하나로 볼 수 있는지다(UE VertsEqual).
bool SameAttributes(const StaticMeshBuildResult& base, Span<const float> a,
                    Span<const float> b) noexcept {
    const uint32 uvAt = UvAt(base);
    return SameValues(a, b, 0, ColorAt, MeshNormalsSameThreshold) &&
           SameValues(a, b, ColorAt, uvAt - ColorAt, ColorsSameThreshold) &&
           SameValues(a, b, uvAt, base.texCoordChannels * UvValues, MeshUvsSameThreshold);
}

// UV 채널의 가중치를 값의 범위로 나눈다(UE — 타일링이 많은 UV가 축소를 막지 않게).
void SetWeights(const StaticMeshBuildResult& base, WorkMesh& work) noexcept {
    for (uint32 index = 0; index < 3; ++index) {
        work.weights[NormalAt + index] = NormalWeight;
        work.weights[TangentAt + index] = TangentWeight;
        work.weights[BinormalAt + index] = TangentWeight;
    }

    const uint32 uvAt = UvAt(base);
    for (uint32 index = ColorAt; index < uvAt; ++index) {
        work.weights[index] = ColorWeight;
    }

    const uint32 vertices = work.VertexCount();
    for (uint32 channel = 0; channel < base.texCoordChannels && vertices != 0; ++channel) {
        const uint32 at = uvAt + channel * UvValues;
        float low = work.attributes[at];
        float high = low;
        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            for (uint32 axis = 0; axis < UvValues; ++axis) {
                const float value =
                    work.attributes[static_cast<usize>(vertex) * work.attributeCount + at + axis];
                low = math::Min(low, value);
                high = math::Max(high, value);
            }
        }

        const float weight = UvWeight / math::Max(1.0f, high - low);
        work.weights[at] = weight;
        work.weights[at + 1] = weight;
    }
}

// 섹션의 삼각형을 묶음 차례로 놓는다(같은 묶음 안은 원래 차례). 묶음이 없으면 order는 빈다.
Result<void> OrderTriangles(const MeshBuildSection& range, Span<const uint32> groups,
                            Array<uint32>& order) noexcept {
    order.Clear();
    if (groups.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = order.TryReserve(range.triangleCount); !reserved) {
        return reserved;
    }

    for (uint32 triangle = 0; triangle < range.triangleCount; ++triangle) {
        (void)order.TryPushBack(range.firstIndex / 3 + triangle);
    }

    algo::Sort(order.View(), [groups](uint32 a, uint32 b) noexcept {
        return groups[a] < groups[b] || (groups[a] == groups[b] && a < b);
    });
    return Result<void>::Success();
}

bool SameKey(Span<const uint32> keys, uint32 a, uint32 b) noexcept {
    return keys.IsEmpty() || keys[a] == keys[b];
}

// indices가 쓰는 정점 수다(대표가 같은 것은 하나로 센다).
Result<void> CountDistinct(const WorkMesh& work, Span<const uint32> indices, Allocator& scratch,
                           uint32& count) noexcept {
    Array<uint8> used(scratch);
    if (auto filled = Fill(used, work.VertexCount(), uint8{0}); !filled) {
        return filled;
    }

    count = 0;
    for (const uint32 index : indices) {
        uint8& seen = used[work.keys[index]];
        count += seen == 0 ? 1 : 0;
        seen = 1;
    }

    return Result<void>::Success();
}

// out의 메시를 targetTriangles까지 제자리에서 줄인다. out.error는 커지기만 한다.
Result<void> SimplifyInPlace(const WorkMesh& work, Span<const uint8> flags,
                             const SimplifyOptions& options, uint32 targetTriangles, float maxError,
                             bool removeSmallParts, Attempt& out) noexcept {
    const double patchArea = work.area * PatchTriangles / math::Max(targetTriangles, uint32{1});
    const float patchSize =
        math::Max(static_cast<float>(math::Sqrt(patchArea)), MeshPointsSameThreshold);
    float weights[MeshSimplifyMaxAttributes] = {};
    for (uint32 index = 0; index < work.attributeCount; ++index) {
        weights[index] = work.weights[index] / patchSize;
    }

    MeshSimplifyInput input;
    input.positions = out.positions.View();
    input.attributes = out.attributes.View();
    input.attributeWeights = Span<const float>(weights, work.attributeCount);
    input.vertexFlags = flags;
    input.indices = out.indices.View();
    input.targetTriangles = targetTriangles;
    input.maxError = maxError;
    input.lockBorders = options.lockBorders;
    // UE 축소기처럼 속성 경계를 비용으로만 다룬다. 경계를 꼭 지키면 여러 갈래로 나뉜 정점(구의 극
    // 따위)을 접지 못해 나머지 부분이 거칠어진다. 머티리얼 경계는 표시로 지킨다.
    input.mode = MeshSimplifyMode::CrossSeams;
    input.removeSmallParts = removeSmallParts;
    // 비어 버린 LOD는 기준 사본이 되어 가장 무거운 LOD가 된다.
    input.keepLargestPart = true;
    auto reduced = SimplifyMesh(input);
    if (!reduced) {
        return Result<void>::Failure(reduced.Error());
    }

    out.error = math::Max(out.error, reduced.Value().error);
    return out.indices.TryResize(static_cast<usize>(reduced.Value().triangleCount) * 3);
}

uint8 HighestLevel(Span<const uint8> levels) noexcept {
    uint8 highest = 0;
    for (const uint8 level : levels) {
        highest = math::Max(highest, level);
    }

    return highest;
}

Result<void> Simplify(const WorkMesh& work, const SimplifyOptions& options, uint32 targetTriangles,
                      Allocator& scratch, Attempt& out) noexcept {
    out.positions.Clear();
    out.attributes.Clear();
    out.indices.Clear();
    out.error = 0.0f;
    if (!out.positions.TryAppend(work.positions.View()) ||
        !out.attributes.TryAppend(work.attributes.View()) ||
        !out.indices.TryAppend(work.indices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 낮은 단계부터 푼다. 뒤 단계의 허용 오차가 더 크므로 out.error도 커지기만 한다.
    const uint8 levels = options.holdError > 0.0f ? HighestLevel(options.heldVertices) : uint8{0};
    const usize targetIndices = static_cast<usize>(targetTriangles) * 3;
    Array<uint8> flags(scratch);
    for (uint8 level = 1; level <= levels && (level == 1 || out.indices.Size() > targetIndices);
         ++level) {
        flags.Clear();
        if (auto copied = flags.TryAppend(work.flags.View()); !copied) {
            return copied;
        }

        for (usize vertex = 0; vertex < flags.Size(); ++vertex) {
            flags[vertex] |= options.heldVertices[vertex] >= level ? MeshSimplifyVertexLocked : 0;
        }

        if (auto done = SimplifyInPlace(work, flags.View(), options, targetTriangles,
                                        options.holdError * static_cast<float>(level), false, out);
            !done) {
            return done;
        }
    }

    if (levels == 0 || out.indices.Size() > targetIndices) {
        if (auto done = SimplifyInPlace(work, work.flags.View(), options, targetTriangles,
                                        NumericLimits<float>::Max(), options.removeSmallParts, out);
            !done) {
            return done;
        }
    }

    return CountDistinct(work, out.indices.View(), scratch, out.usedVertices);
}

// 삼각형의 섹션이다. 경계를 넘은 축소가 다른 섹션의 정점을 골랐으면 세 꼭짓점 가운데 많은 쪽이다.
uint32 TriangleSection(const WorkMesh& work, const uint32* corners) noexcept {
    const uint32 a = work.partSections[work.parts[corners[0]]];
    const uint32 b = work.partSections[work.parts[corners[1]]];
    const uint32 c = work.partSections[work.parts[corners[2]]];
    return b == c ? b : a;
}

float Clamp01(float value) noexcept {
    return math::Min(math::Max(value, 0.0f), 1.0f);
}

// 축소가 섞은 속성을 다시 바른 값으로 고쳐 out의 정점으로 더한다(UE CorrectAttributes).
Result<void> AppendVertex(const Attempt& reduced, uint32 vertex, const WorkMesh& work,
                          StaticMeshBuildResult& out) noexcept {
    const Span<const float> values = reduced.attributes.View().Slice(
        static_cast<usize>(vertex) * work.attributeCount, work.attributeCount);
    const Vec3 normal = mesh_build::SafeNormal(GetVector(values, NormalAt));
    Vec3 tangent = GetVector(values, TangentAt);
    const float along = mesh_build::Dot3(tangent, normal);
    tangent = mesh_build::SafeNormal(Vec3(
        tangent.x - normal.x * along, tangent.y - normal.y * along, tangent.z - normal.z * along));
    const float sign =
        mesh_build::BasisDeterminantSign(tangent, GetVector(values, BinormalAt), normal);
    if (!out.positions.TryPushBack(reduced.positions[vertex]) || !out.normals.TryPushBack(normal) ||
        !out.tangents.TryPushBack(tangent) || !out.binormalSigns.TryPushBack(sign)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace

bool ValidBase(const StaticMeshBuildResult& base) noexcept {
    const usize vertices = base.positions.Size();
    if (vertices > NumericLimits<uint32>::Max() || base.normals.Size() != vertices ||
        base.tangents.Size() != vertices || base.binormalSigns.Size() != vertices ||
        base.texCoordChannels > MeshMaxTexCoords ||
        base.texCoords.Size() != vertices * base.texCoordChannels ||
        (!base.colors.IsEmpty() && base.colors.Size() != vertices) ||
        base.indices.Size() % 3 != 0 || base.indices.Size() > NumericLimits<uint32>::Max()) {
        return false;
    }

    for (const Vec3& position : base.positions) {
        if (!mesh_build::IsFiniteVector(position)) {
            return false;
        }
    }

    for (const uint32 index : base.indices) {
        if (index >= vertices) {
            return false;
        }
    }

    for (const MeshBuildSection& section : base.sections) {
        if (static_cast<uint64>(section.firstIndex) +
                static_cast<uint64>(section.triangleCount) * 3 >
            base.indices.Size()) {
            return false;
        }
    }

    return true;
}

Result<void> CopyBase(const StaticMeshBuildResult& base, StaticMeshBuildResult& out) noexcept {
    out.texCoordChannels = base.texCoordChannels;
    out.bounds = base.bounds;
    if (!out.positions.TryAppend(base.positions.View()) ||
        !out.normals.TryAppend(base.normals.View()) ||
        !out.tangents.TryAppend(base.tangents.View()) ||
        !out.binormalSigns.TryAppend(base.binormalSigns.View()) ||
        !out.texCoords.TryAppend(base.texCoords.View()) ||
        !out.colors.TryAppend(base.colors.View()) || !out.indices.TryAppend(base.indices.View()) ||
        !out.sections.TryAppend(base.sections.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> BuildWorkMesh(const StaticMeshBuildResult& base, const WorkOptions& options,
                           Allocator& scratch, WorkMesh& work) noexcept {
    const uint32 vertices = base.VertexCount();
    const uint32 baseValues = UvAt(base) + base.texCoordChannels * UvValues;
    work.attributeCount = baseValues + options.extraValues;
    Array<uint32> owners(scratch);
    // 이음매 양쪽의 위치는 계산 오차만큼 어긋날 수 있다. 다르게 보면 이음매가 열린 경계가 되어
    // 접기가 일찍 막히고 틈이 벌어진다.
    const float threshold = math::Max(options.weldingThreshold, MeshPointsSameThreshold);
    if (auto found = FindPositionOwners(base.positions.View(), threshold, owners); !found) {
        return found;
    }

    // base 정점 → 지금 부분의 새 정점이다. 부분 번호가 다르면 아직 만들지 않은 것이다.
    Array<uint32> mapped(scratch);
    Array<uint32> mappedPart(scratch);
    // 위치 정점 → 지금 섹션에서 그 위치에 마지막으로 만든 새 정점과 그 위치를 마지막으로 쓴 부분,
    // 새 정점 → 앞서 만든 새 정점.
    Array<uint32> chain(scratch);
    Array<uint32> chainPart(scratch);
    Array<uint32> previous(scratch);
    Array<uint8> shared(scratch);
    Array<uint32> newOwners(scratch);
    Array<uint32> order(scratch);
    if (!Fill(mapped, vertices, NoVertex) || !Fill(mappedPart, vertices, NoVertex) ||
        !Fill(chain, vertices, NoVertex) || !Fill(chainPart, vertices, NoVertex) ||
        !Fill(shared, vertices, uint8{0}) || !work.indices.TryReserve(base.indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    float values[MeshSimplifyMaxAttributes] = {};
    const Span<float> attributes(values, work.attributeCount);
    for (uint32 section = 0; section < base.sections.Size(); ++section) {
        if (!options.droppedSections.IsEmpty() && options.droppedSections[section] != 0) {
            continue;
        }

        const MeshBuildSection& range = base.sections[section];
        const uint32 firstTriangle = range.firstIndex / 3;
        if (auto ordered = OrderTriangles(range, options.triangleGroups, order); !ordered) {
            return ordered;
        }

        uint32 part = NoVertex;
        uint32 group = 0;
        for (uint32 at = 0; at < range.triangleCount; ++at) {
            const uint32 triangle = order.IsEmpty() ? firstTriangle + at : order[at];
            const usize first = range.firstIndex + static_cast<usize>(triangle - firstTriangle) * 3;
            const uint32* const corners = &base.indices[first];
            const Vec3& a = base.positions[owners[corners[0]]];
            const Vec3& b = base.positions[owners[corners[1]]];
            const Vec3& c = base.positions[owners[corners[2]]];
            if (mesh_build::PointsEqual(a, b, MeshPointsSameThreshold) ||
                mesh_build::PointsEqual(b, c, MeshPointsSameThreshold) ||
                mesh_build::PointsEqual(c, a, MeshPointsSameThreshold)) {
                continue;
            }

            const uint32 wanted =
                options.triangleGroups.IsEmpty() ? 0 : options.triangleGroups[triangle];
            if (part == NoVertex || wanted != group) {
                part = static_cast<uint32>(work.partSections.Size());
                group = wanted;
                if (auto added = work.partSections.TryPushBack(section); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = corners[corner];
                if (mappedPart[vertex] != part) {
                    const uint32 owner = owners[vertex];
                    if (chainPart[owner] != part) {
                        shared[owner] = chainPart[owner] != NoVertex ? 1 : shared[owner];
                        chainPart[owner] = part;
                    }

                    if (chain[owner] != NoVertex &&
                        work.partSections[work.parts[chain[owner]]] != section) {
                        chain[owner] = NoVertex;
                    }

                    ReadAttributes(base, vertex, attributes);
                    for (uint32 extra = 0; extra < options.extraValues; ++extra) {
                        attributes[baseValues + extra] =
                            options
                                .extraAttributes[static_cast<usize>(vertex) * options.extraValues +
                                                 extra];
                    }

                    // 같은 부분에 같은 정점이 있으면 그것을 쓴다. 다른 부분에만 있으면 결과에서
                    // 하나가 되게 대표를 나눈다.
                    uint32 same = chain[owner];
                    uint32 twin = NoVertex;
                    for (; same != NoVertex; same = previous[same]) {
                        if (!SameKey(options.vertexKeys, vertex, work.sources[same]) ||
                            !SameAttributes(base, attributes,
                                            work.attributes.View().Slice(static_cast<usize>(same) *
                                                                             work.attributeCount,
                                                                         work.attributeCount))) {
                            continue;
                        }

                        if (work.parts[same] == part) {
                            break;
                        }

                        twin = same;
                    }

                    if (same == NoVertex) {
                        same = work.VertexCount();
                        if (!work.positions.TryPushBack(base.positions[owner]) ||
                            !work.attributes.TryAppend(attributes) ||
                            !work.parts.TryPushBack(part) || !work.sources.TryPushBack(vertex) ||
                            !work.keys.TryPushBack(twin == NoVertex ? same : work.keys[twin]) ||
                            !newOwners.TryPushBack(owner) || !previous.TryPushBack(chain[owner])) {
                            return Result<void>::Failure(ErrorCode::OutOfMemory);
                        }

                        chain[owner] = same;
                    }

                    mapped[vertex] = same;
                    mappedPart[vertex] = part;
                }

                (void)work.indices.TryPushBack(mapped[vertex]);
            }

            work.area += static_cast<double>(Cross(b - a, c - a).Length()) * 0.5;
        }
    }

    if (auto reserved = work.flags.TryReserve(work.VertexCount()); !reserved) {
        return reserved;
    }

    for (const uint32 owner : newOwners) {
        (void)work.flags.TryPushBack(shared[owner] != 0 ? MeshSimplifyVertexKeepSeam : uint8{0});
    }

    SetWeights(base, work);
    for (uint32 extra = 0; extra < options.extraValues; ++extra) {
        work.weights[baseValues + extra] = options.extraWeight;
    }

    return CountDistinct(work, work.indices.View(), scratch, work.distinctVertices);
}

uint32 CountTarget(uint32 count, float percent, uint32 maximum, uint32 minimum) noexcept {
    // 설정은 0–1이지만 저장된 값은 검사하지 않으므로 범위를 자른다(NaN은 줄이지 않음).
    const double ratio = percent < 1.0f ? math::Max(static_cast<double>(percent), 0.0) : 1.0;
    const auto scaled = static_cast<uint32>(math::Ceil(static_cast<double>(count) * ratio));
    return math::Min(count, math::Max(math::Min(scaled, maximum), minimum));
}

Result<void> SimplifyToTargets(const WorkMesh& work, const Targets& targets,
                               const SimplifyOptions& options, Allocator& scratch,
                               Attempt& best) noexcept {
    uint32 triangles = targets.triangles;
    if (targets.vertices < work.distinctVertices) {
        const double ratio =
            static_cast<double>(targets.vertices) / static_cast<double>(work.distinctVertices);
        const auto guess =
            static_cast<uint32>(math::Ceil(static_cast<double>(work.TriangleCount()) * ratio));
        triangles = math::Min(triangles, math::Max(guess, uint32{1}));
    }

    for (uint32 attempt = 0; attempt < MaxVertexTargetTries; ++attempt) {
        if (auto done = Simplify(work, options, triangles, scratch, best); !done) {
            return done;
        }

        // 더 줄지 않으면 여기까지다.
        if (best.usedVertices <= targets.vertices ||
            best.indices.Size() > static_cast<usize>(triangles) * 3 || triangles <= 1) {
            break;
        }

        const auto scaled = static_cast<uint32>(static_cast<double>(triangles) *
                                                static_cast<double>(targets.vertices) /
                                                static_cast<double>(best.usedVertices));
        triangles = math::Max(math::Min(scaled, triangles - 1), uint32{1});
    }

    return Result<void>::Success();
}

Result<void> BuildResult(const StaticMeshBuildResult& base, const WorkMesh& work,
                         const Attempt& reduced, Allocator& scratch, StaticMeshBuildResult& out,
                         Array<uint32>* sources) noexcept {
    const usize triangles = reduced.indices.Size() / 3;
    const usize sectionCount = base.sections.Size();
    // 섹션마다 모은 삼각형 번호다(차례는 축소 결과 그대로).
    Array<uint32> starts(scratch);
    Array<uint32> ordered(scratch);
    Array<uint32> mapped(scratch);
    Array<uint32> mappedSection(scratch);
    // 결과 정점마다의 작업 정점이다.
    Array<uint32> picked(scratch);
    if (!Fill(starts, sectionCount + 1, uint32{0}) || !Fill(ordered, triangles, uint32{0}) ||
        !Fill(mapped, work.VertexCount(), NoVertex) ||
        !Fill(mappedSection, work.VertexCount(), NoVertex) ||
        !out.indices.TryReserve(reduced.indices.Size()) || !out.sections.TryReserve(sectionCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize triangle = 0; triangle < triangles; ++triangle) {
        ++starts[TriangleSection(work, &reduced.indices[triangle * 3]) + 1];
    }

    for (usize section = 0; section < sectionCount; ++section) {
        starts[section + 1] += starts[section];
    }

    Array<uint32> next(scratch);
    if (auto copied = next.TryAppend(starts.View()); !copied) {
        return copied;
    }

    for (usize triangle = 0; triangle < triangles; ++triangle) {
        ordered[next[TriangleSection(work, &reduced.indices[triangle * 3])]++] =
            static_cast<uint32>(triangle);
    }

    for (uint32 index = 0; index < sectionCount; ++index) {
        MeshBuildSection section;
        section.materialIndex = base.sections[index].materialIndex;
        section.castShadow = base.sections[index].castShadow;
        section.triangleCount = starts[index + 1] - starts[index];
        if (section.triangleCount != 0) {
            section.firstIndex = static_cast<uint32>(out.indices.Size());
            section.minVertex = NoVertex;
        }

        for (uint32 at = starts[index]; at < starts[index + 1]; ++at) {
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = reduced.indices[static_cast<usize>(ordered[at]) * 3 + corner];
                const uint32 key = work.keys[vertex];
                if (mappedSection[key] != index) {
                    mappedSection[key] = index;
                    mapped[key] = out.VertexCount();
                    if (!picked.TryPushBack(vertex)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    if (auto appended = AppendVertex(reduced, vertex, work, out); !appended) {
                        return appended;
                    }
                }

                const uint32 written = mapped[key];
                section.minVertex = math::Min(section.minVertex, written);
                section.maxVertex = math::Max(section.maxVertex, written);
                (void)out.indices.TryPushBack(written);
            }
        }

        (void)out.sections.TryPushBack(section);
    }

    const auto attribute = [&](uint32 vertex, uint32 at) noexcept {
        return reduced.attributes[static_cast<usize>(vertex) * work.attributeCount + at];
    };
    out.texCoordChannels = base.texCoordChannels;
    const uint32 uvAt = UvAt(base);
    if (!out.texCoords.TryReserve(picked.Size() * base.texCoordChannels) ||
        !out.colors.TryReserve(base.colors.IsEmpty() ? 0 : picked.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 channel = 0; channel < base.texCoordChannels; ++channel) {
        const uint32 at = uvAt + channel * UvValues;
        for (const uint32 vertex : picked) {
            (void)out.texCoords.TryPushBack(Vec2(attribute(vertex, at), attribute(vertex, at + 1)));
        }
    }

    for (usize index = 0; !base.colors.IsEmpty() && index < picked.Size(); ++index) {
        const uint32 vertex = picked[index];
        (void)out.colors.TryPushBack(
            Vec4(Clamp01(attribute(vertex, ColorAt)), Clamp01(attribute(vertex, ColorAt + 1)),
                 Clamp01(attribute(vertex, ColorAt + 2)), Clamp01(attribute(vertex, ColorAt + 3))));
    }

    out.bounds =
        mesh_build::ComputeBounds(out.positions.View(), Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 0.0));
    out.maxDeviation = reduced.error;
    if (sources != nullptr) {
        sources->Clear();
        if (auto reserved = sources->TryReserve(picked.Size()); !reserved) {
            return reserved;
        }

        for (const uint32 vertex : picked) {
            (void)sources->TryPushBack(work.sources[vertex]);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_reduction
