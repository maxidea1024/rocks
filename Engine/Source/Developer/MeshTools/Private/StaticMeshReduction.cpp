#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <MeshReduction/MeshSimplify.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <MeshTools/StaticMeshReduction.h>
#include <Platform/FloatingPointEnvironment.h>

#include "MeshBuildInternal.h"

// 정적 메시 LOD 축소(Docs/Design/MeshAnimationAssets 5.7.1절, UE QuadricMeshReduction.cpp
// ReduceMeshDescription).
namespace rocks {

namespace {

namespace static_mesh_reduction {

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

constexpr uint32 NoVertex = MeshNoIndex;

// 축소기에 넣는 메시다. 머티리얼 경계를 지키려고 정점을 섹션마다 따로 둔다.
struct WorkMesh {
    explicit WorkMesh(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), flags(allocator), sections(allocator),
          indices(allocator) {
    }

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(positions.Size());
    }

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(indices.Size() / 3);
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint8> flags;
    // 정점이 속한 섹션이다.
    Array<uint32> sections;
    Array<uint32> indices;
    uint32 attributeCount = 0;
    // 넓이(cm²)다.
    double area = 0.0;
    float weights[MeshSimplifyMaxAttributes] = {};
};

// 축소 한 번의 결과다(배열은 정점 수가 그대로다 — 쓰이지 않는 정점이 남는다).
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator) {
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    uint32 usedVertices = 0;
    float error = 0.0f;
};

struct Targets {
    uint32 triangles = 0;
    uint32 vertices = 0;
};

Result<void> Invalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

template <class T>
Result<void> Fill(Array<T>& array, usize count, const T& value) noexcept {
    array.Clear();
    auto items = array.TryAppendUninitialized(count);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (T& item : items.Value()) {
        item = value;
    }

    return Result<void>::Success();
}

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

// base에서 축소기 입력을 만든다: 가까운 위치를 합치고, 퇴화 삼각형을 빼고, 정점을 섹션마다 나누고,
// 여러 섹션이 쓰는 위치에 머티리얼 경계 표시를 둔다.
Result<void> BuildWorkMesh(const StaticMeshBuildResult& base, float weldingThreshold,
                           Allocator& scratch, WorkMesh& work) noexcept {
    const uint32 vertices = base.VertexCount();
    work.attributeCount = UvAt(base) + base.texCoordChannels * UvValues;
    Array<uint32> owners(scratch);
    if (auto found = FindPositionOwners(base.positions.View(), weldingThreshold, owners); !found) {
        return found;
    }

    // base 정점 → 지금 섹션의 새 정점이다. 섹션 번호가 다르면 아직 만들지 않은 것이다.
    Array<uint32> mapped(scratch);
    Array<uint32> mappedSection(scratch);
    // 위치 정점 → 지금 섹션에서 그 위치에 마지막으로 만든 새 정점, 그 새 정점 → 앞서 만든 새 정점.
    Array<uint32> chain(scratch);
    Array<uint32> chainSection(scratch);
    Array<uint32> previous(scratch);
    Array<uint8> shared(scratch);
    Array<uint32> newOwners(scratch);
    if (!Fill(mapped, vertices, NoVertex) || !Fill(mappedSection, vertices, NoVertex) ||
        !Fill(chain, vertices, NoVertex) || !Fill(chainSection, vertices, NoVertex) ||
        !Fill(shared, vertices, uint8{0}) || !work.indices.TryReserve(base.indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    float values[MeshSimplifyMaxAttributes] = {};
    const Span<float> attributes(values, work.attributeCount);
    for (uint32 section = 0; section < base.sections.Size(); ++section) {
        const MeshBuildSection& range = base.sections[section];
        for (uint32 triangle = 0; triangle < range.triangleCount; ++triangle) {
            const usize first = range.firstIndex + static_cast<usize>(triangle) * 3;
            const uint32* const corners = &base.indices[first];
            const Vec3& a = base.positions[owners[corners[0]]];
            const Vec3& b = base.positions[owners[corners[1]]];
            const Vec3& c = base.positions[owners[corners[2]]];
            if (mesh_build::PointsEqual(a, b, MeshPointsSameThreshold) ||
                mesh_build::PointsEqual(b, c, MeshPointsSameThreshold) ||
                mesh_build::PointsEqual(c, a, MeshPointsSameThreshold)) {
                continue;
            }

            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = corners[corner];
                if (mappedSection[vertex] != section) {
                    const uint32 owner = owners[vertex];
                    if (chainSection[owner] != section) {
                        shared[owner] = chainSection[owner] != NoVertex ? 1 : shared[owner];
                        chainSection[owner] = section;
                        chain[owner] = NoVertex;
                    }

                    ReadAttributes(base, vertex, attributes);
                    uint32 same = chain[owner];
                    while (same != NoVertex &&
                           !SameAttributes(base, attributes,
                                           work.attributes.View().Slice(static_cast<usize>(same) *
                                                                            work.attributeCount,
                                                                        work.attributeCount))) {
                        same = previous[same];
                    }

                    if (same == NoVertex) {
                        same = work.VertexCount();
                        if (!work.positions.TryPushBack(base.positions[owner]) ||
                            !work.attributes.TryAppend(attributes) ||
                            !work.sections.TryPushBack(section) || !newOwners.TryPushBack(owner) ||
                            !previous.TryPushBack(chain[owner])) {
                            return Result<void>::Failure(ErrorCode::OutOfMemory);
                        }

                        chain[owner] = same;
                    }

                    mapped[vertex] = same;
                    mappedSection[vertex] = section;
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
    return Result<void>::Success();
}

uint32 CountTarget(uint32 count, float percent, uint32 maximum, uint32 minimum) noexcept {
    // 설정은 0–1이지만 저장된 값은 검사하지 않으므로 범위를 자른다(NaN은 줄이지 않음).
    const double ratio = percent < 1.0f ? math::Max(static_cast<double>(percent), 0.0) : 1.0;
    const auto scaled = static_cast<uint32>(math::Ceil(static_cast<double>(count) * ratio));
    return math::Min(count, math::Max(math::Min(scaled, maximum), minimum));
}

Targets ChooseTargets(const MeshReductionSettings& settings, const WorkMesh& work) noexcept {
    Targets targets;
    targets.triangles = work.TriangleCount();
    targets.vertices = work.VertexCount();
    if (settings.terminationCriterion != MeshReductionTermination::Vertices) {
        targets.triangles = CountTarget(targets.triangles, settings.percentTriangles,
                                        settings.maxTriangles, StaticMeshReductionMinTriangles);
    }

    if (settings.terminationCriterion != MeshReductionTermination::Triangles) {
        targets.vertices = CountTarget(targets.vertices, settings.percentVertices,
                                       settings.maxVertices, StaticMeshReductionMinVertices);
    }

    return targets;
}

Result<void> Simplify(const WorkMesh& work, uint32 targetTriangles, Allocator& scratch,
                      Attempt& out) noexcept {
    out.positions.Clear();
    out.attributes.Clear();
    out.indices.Clear();
    if (!out.positions.TryAppend(work.positions.View()) ||
        !out.attributes.TryAppend(work.attributes.View()) ||
        !out.indices.TryAppend(work.indices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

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
    input.vertexFlags = work.flags.View();
    input.indices = out.indices.View();
    input.targetTriangles = targetTriangles;
    // UE 축소기처럼 속성 경계를 비용으로만 다룬다. 경계를 꼭 지키면 여러 갈래로 나뉜 정점(구의 극
    // 따위)을 접지 못해 나머지 부분이 거칠어진다. 머티리얼 경계는 표시로 지킨다.
    input.mode = MeshSimplifyMode::CrossSeams;
    input.removeSmallParts = true;
    auto reduced = SimplifyMesh(input);
    if (!reduced) {
        return Result<void>::Failure(reduced.Error());
    }

    out.error = reduced.Value().error;
    if (auto resized = out.indices.TryResize(static_cast<usize>(reduced.Value().triangleCount) * 3);
        !resized) {
        return resized;
    }

    Array<uint8> used(scratch);
    if (auto filled = Fill(used, work.VertexCount(), uint8{0}); !filled) {
        return filled;
    }

    out.usedVertices = 0;
    for (const uint32 index : out.indices) {
        out.usedVertices += used[index] == 0 ? 1 : 0;
        used[index] = 1;
    }

    return Result<void>::Success();
}

// 목표까지 줄인다.
Result<void> SimplifyToTargets(const WorkMesh& work, const Targets& targets, Allocator& scratch,
                               Attempt& best) noexcept {
    uint32 triangles = targets.triangles;
    if (targets.vertices < work.VertexCount()) {
        const double ratio =
            static_cast<double>(targets.vertices) / static_cast<double>(work.VertexCount());
        const auto guess =
            static_cast<uint32>(math::Ceil(static_cast<double>(work.TriangleCount()) * ratio));
        triangles = math::Min(triangles, math::Max(guess, uint32{1}));
    }

    for (uint32 attempt = 0; attempt < MaxVertexTargetTries; ++attempt) {
        if (auto done = Simplify(work, triangles, scratch, best); !done) {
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

// 삼각형의 섹션이다. 경계를 넘은 축소가 다른 섹션의 정점을 골랐으면 세 꼭짓점 가운데 많은 쪽이다.
uint32 TriangleSection(const WorkMesh& work, const uint32* corners) noexcept {
    const uint32 a = work.sections[corners[0]];
    const uint32 b = work.sections[corners[1]];
    const uint32 c = work.sections[corners[2]];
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

// 축소 결과를 섹션 차례의 빌드 결과로 만든다. 쓰이지 않는 정점은 뺀다.
Result<void> BuildResult(const StaticMeshBuildResult& base, const WorkMesh& work,
                         const Attempt& reduced, Allocator& scratch,
                         StaticMeshBuildResult& out) noexcept {
    const usize triangles = reduced.indices.Size() / 3;
    const usize sectionCount = base.sections.Size();
    // 섹션마다 모은 삼각형 번호다(차례는 축소 결과 그대로).
    Array<uint32> starts(scratch);
    Array<uint32> ordered(scratch);
    Array<uint32> mapped(scratch);
    Array<uint32> mappedSection(scratch);
    Array<uint32> sources(scratch);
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
                if (mappedSection[vertex] != index) {
                    mappedSection[vertex] = index;
                    mapped[vertex] = out.VertexCount();
                    if (!sources.TryPushBack(vertex)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    if (auto appended = AppendVertex(reduced, vertex, work, out); !appended) {
                        return appended;
                    }
                }

                const uint32 written = mapped[vertex];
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
    if (!out.texCoords.TryReserve(sources.Size() * base.texCoordChannels) ||
        !out.colors.TryReserve(base.colors.IsEmpty() ? 0 : sources.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 channel = 0; channel < base.texCoordChannels; ++channel) {
        const uint32 at = uvAt + channel * UvValues;
        for (const uint32 vertex : sources) {
            (void)out.texCoords.TryPushBack(Vec2(attribute(vertex, at), attribute(vertex, at + 1)));
        }
    }

    for (usize index = 0; !base.colors.IsEmpty() && index < sources.Size(); ++index) {
        const uint32 vertex = sources[index];
        (void)out.colors.TryPushBack(
            Vec4(Clamp01(attribute(vertex, ColorAt)), Clamp01(attribute(vertex, ColorAt + 1)),
                 Clamp01(attribute(vertex, ColorAt + 2)), Clamp01(attribute(vertex, ColorAt + 3))));
    }

    out.bounds =
        mesh_build::ComputeBounds(out.positions.View(), Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 0.0));
    out.maxDeviation = reduced.error;
    return Result<void>::Success();
}

Result<void> Reduce(const StaticMeshBuildResult& base, const MeshReductionSettings& settings,
                    Allocator& scratch, StaticMeshBuildResult& out) noexcept {
    WorkMesh work(scratch);
    if (auto built = BuildWorkMesh(base, settings.weldingThreshold, scratch, work); !built) {
        return built;
    }

    const Targets targets = ChooseTargets(settings, work);
    if (work.indices.IsEmpty() ||
        (targets.triangles >= work.TriangleCount() && targets.vertices >= work.VertexCount())) {
        return CopyBase(base, out);
    }

    Attempt reduced(scratch);
    if (auto done = SimplifyToTargets(work, targets, scratch, reduced); !done) {
        return done;
    }

    return reduced.indices.IsEmpty() ? CopyBase(base, out)
                                     : BuildResult(base, work, reduced, scratch, out);
}

struct Job {
    const StaticMeshBuildResult* base = nullptr;
    const MeshReductionSettings* settings = nullptr;
    Allocator* scratch = nullptr;
    StaticMeshBuildResult* out = nullptr;
    Result<void> status = Result<void>::Success();
};

} // namespace static_mesh_reduction

} // namespace

Result<void> ReduceStaticMeshLod(const StaticMeshBuildResult& base,
                                 const MeshReductionSettings& settings, StaticMeshBuildResult& out,
                                 Allocator* scratch) noexcept {
    if (&base == &out || !static_mesh_reduction::ValidBase(base) ||
        !math::IsFinite(settings.weldingThreshold) || settings.weldingThreshold < 0.0f) {
        return static_mesh_reduction::Invalid();
    }

    Allocator& allocator = out.positions.GetAllocator();
    StaticMeshBuildResult result(allocator);
    static_mesh_reduction::Job job;
    job.base = &base;
    job.settings = &settings;
    job.scratch = scratch != nullptr ? scratch : &allocator;
    job.out = &result;
    if (IsMeshReductionActive(settings, base.VertexCount(),
                              static_cast<uint32>(base.indices.Size() / 3))) {
        platform::RunWithDeterministicFloatingPoint(
            [](void* context) noexcept {
                auto& reduce = *static_cast<static_mesh_reduction::Job*>(context);
                reduce.status = static_mesh_reduction::Reduce(*reduce.base, *reduce.settings,
                                                              *reduce.scratch, *reduce.out);
            },
            &job);
    } else {
        job.status = static_mesh_reduction::CopyBase(base, result);
    }

    if (!job.status) {
        return Result<void>::Failure(job.status.Error());
    }

    out = Move(result);
    return Result<void>::Success();
}

} // namespace rocks
