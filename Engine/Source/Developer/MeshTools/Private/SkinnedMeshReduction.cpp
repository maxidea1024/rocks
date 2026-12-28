#include <MeshTools/SkinnedMeshReduction.h>

#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/FloatingPointEnvironment.h>

#include "MeshBuildInternal.h"
#include "MeshReductionWork.h"
#include "SkinInfluenceRebuild.h"

// 스킨 메시 LOD 축소(Docs/Design/MeshAnimationAssets 6.8.1절, UE SkeletalMeshReductionPlugin.cpp
// ReduceSkeletalLODModel·SimplifyMesh)다. 줄이는 방법은 정적 메시와 같고(MeshReductionWork.h), 본
// 영향과 스킨에만 있는 설정을 더한다.
namespace rocks {

namespace {

namespace skinned_mesh_reduction {

using namespace mesh_reduction;

// 본 영향 속성이다. 본마다 단위 방향을 정하고 가중치로 섞은 벡터를 견준다. 가중치는 UE의 본 값과
// 같다.
constexpr uint32 SkinValues = 3;
constexpr float SkinWeight = 0.25f;

// 방향을 고르는 3차원 황금비 수열의 걸음이다(x⁴ = x + 1의 해 g에서 1/g, 1/g², 1/g³).
constexpr double DirectionSteps[SkinValues] = {0.8191725133961645, 0.6710436067037893,
                                               0.5497004779019703};
constexpr float ShortDirectionSquared = 1.0e-4f;

// 색이 다르다고 보는 거리다(UE SetColorEdgeLocked).
constexpr float ColorEdgeThreshold = 1.0e-3f;

struct Reduction {
    const SkinnedMeshReductionInput& input;
    const SkinnedMeshBuildResult& base;
    Allocator& scratch;
};

// base에서 고른 정점과 그 정점이 영향을 빌려 올 정점이다.
struct Picks {
    explicit Picks(Allocator& allocator) noexcept : vertices(allocator), influences(allocator) {
    }

    Array<uint32> vertices;
    Array<uint32> influences;
};

Vec3 BoneDirection(uint32 bone) noexcept {
    float values[SkinValues] = {};
    for (uint32 axis = 0; axis < SkinValues; ++axis) {
        const double at = static_cast<double>(bone + 1) * DirectionSteps[axis];
        values[axis] = static_cast<float>((at - math::Floor(at)) * 2.0 - 1.0);
    }

    const Vec3 direction(values[0], values[1], values[2]);
    return mesh_build::SquareSum(direction) < ShortDirectionSquared
               ? Vec3(1.0f, 0.0f, 0.0f)
               : mesh_build::SafeNormal(direction);
}

Span<const BoneInfluence> InfluencesOf(const SkinnedMeshBuildResult& base,
                                       Span<const BoneInfluence> all, uint32 vertex) noexcept {
    return all.Slice(static_cast<usize>(vertex) * base.influencesPerVertex,
                     base.influencesPerVertex);
}

// 가장 큰 영향의 메시 본이다(칸은 가중치 내림차순이다).
uint32 LeadingBone(const SkinnedMeshBuildResult& base, uint32 vertex) noexcept {
    return base.boneMap[InfluencesOf(base, base.influences.View(), vertex)[0].boneIndex];
}

bool SameInfluences(const SkinnedMeshBuildResult& base, Span<const BoneInfluence> all, uint32 a,
                    uint32 b) noexcept {
    const Span<const BoneInfluence> left = InfluencesOf(base, all, a);
    const Span<const BoneInfluence> right = InfluencesOf(base, all, b);
    for (usize slot = 0; slot < left.Size(); ++slot) {
        if (!(left[slot] == right[slot])) {
            return false;
        }
    }

    return true;
}

bool SameSkin(const SkinnedMeshBuildResult& base, uint32 a, uint32 b) noexcept {
    if (!SameInfluences(base, base.influences.View(), a, b)) {
        return false;
    }

    for (const SkinWeightProfileBuild& profile : base.profiles) {
        if (!SameInfluences(base, profile.influences.View(), a, b)) {
            return false;
        }
    }

    return true;
}

bool DropsSection(const Reduction& reduction, usize section) noexcept {
    const Span<const uint8> dropped = reduction.input.droppedSections;
    return !dropped.IsEmpty() && dropped[section] != 0;
}

// 정점마다 위치가 같은 첫 정점을 고른다. 빼는 섹션의 정점은 고르지 않는다.
Result<void> FindKeptPositions(const Reduction& reduction, Array<uint32>& shared) noexcept {
    const StaticMeshBuildResult& mesh = reduction.base.mesh;
    Array<uint8> kept(reduction.scratch);
    Array<uint32> first(reduction.scratch);
    if (!Fill(shared, mesh.VertexCount(), NoVertex) || !Fill(first, mesh.VertexCount(), NoVertex) ||
        !Fill(kept, mesh.VertexCount(), uint8{0})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto found = FindSharedPositions(mesh.positions.View(), shared.View()); !found) {
        return found;
    }

    for (usize index = 0; index < mesh.sections.Size(); ++index) {
        const MeshBuildSection& section = mesh.sections[index];
        for (uint32 at = 0; !DropsSection(reduction, index) && at < section.triangleCount * 3;
             ++at) {
            kept[mesh.indices[section.firstIndex + at]] = 1;
        }
    }

    for (uint32 vertex = 0; vertex < mesh.VertexCount(); ++vertex) {
        if (kept[vertex] != 0) {
            uint32& head = first[shared[vertex]];
            head = head == NoVertex ? vertex : head;
            shared[vertex] = head;
        }
    }

    return Result<void>::Success();
}

// 정점마다 heads가 준 첫 정점부터 same인 정점을 찾아 out에 적는다. 없으면 자기 번호다. 계약:
// heads[heads[v]] == heads[v]이고 heads[v] <= v다.
template <class Same>
Result<void> SplitGroups(Span<const uint32> heads, Allocator& scratch, Array<uint32>& out,
                         const Same& same) noexcept {
    // 첫 정점마다 서로 다른 정점의 사슬이다.
    Array<uint32> next(scratch);
    const auto vertices = static_cast<uint32>(heads.Size());
    if (!Fill(out, vertices, NoVertex) || !Fill(next, vertices, NoVertex)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        uint32 at = heads[vertex];
        while (at != vertex && !same(at, vertex)) {
            if (next[at] == NoVertex) {
                next[at] = vertex;
            }

            at = next[at];
        }

        out[vertex] = at;
    }

    return Result<void>::Success();
}

// 정점마다 영향을 빌려 올 정점을 고른다. merge면 위치가 같은 첫 정점이고(UE
// bMergeCoincidentVertBones), 아니면 위치와 영향이 모두 같은 첫 정점이다.
Result<void> FindInfluenceOwners(const Reduction& reduction, bool merge,
                                 Array<uint32>& owners) noexcept {
    const SkinnedMeshBuildResult& base = reduction.base;
    Array<uint32> shared(reduction.scratch);
    if (auto found = FindKeptPositions(reduction, shared); !found) {
        return found;
    }

    if (merge) {
        owners = Move(shared);
        return Result<void>::Success();
    }

    return SplitGroups(
        shared.View(), reduction.scratch, owners,
        [&base](uint32 left, uint32 right) noexcept { return SameSkin(base, left, right); });
}

// 정점 하나의 morph 변화량이 있는 자리다.
struct MorphEntry {
    uint32 morph = 0;
    uint32 delta = 0;
};

// owners가 같은 정점 가운데 모든 morph의 변화량까지 같은 것만 같은 키로 묶는다. 위치·속성이 같아도
// 다르게 움직이는 정점(다문 입술의 위아래)은 합치지 않는다(6.8.1절 4).
Result<void> SplitByMorphs(const Reduction& reduction, Span<const uint32> owners,
                           Array<uint32>& keys) noexcept {
    const Array<MorphTargetBuild>& morphs = reduction.base.morphTargets;
    const uint32 vertices = reduction.base.mesh.VertexCount();
    // 정점 v의 변화량은 entries의 [starts[v], starts[v + 1])이고 morph 차례다.
    Array<uint32> starts(reduction.scratch);
    Array<uint32> filled(reduction.scratch);
    if (!Fill(starts, vertices + 1, uint32{0}) || !Fill(filled, vertices, uint32{0})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const MorphTargetBuild& morph : morphs) {
        for (const MorphTargetDelta& delta : morph.deltas) {
            ++starts[delta.vertex + 1];
        }
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        starts[vertex + 1] += starts[vertex];
    }

    Array<MorphEntry> entries(reduction.scratch);
    if (auto sized = entries.TryResize(starts[vertices]); !sized) {
        return sized;
    }

    for (uint32 morph = 0; morph < morphs.Size(); ++morph) {
        const Array<MorphTargetDelta>& deltas = morphs[morph].deltas;
        for (uint32 index = 0; index < deltas.Size(); ++index) {
            const uint32 vertex = deltas[index].vertex;
            entries[starts[vertex] + filled[vertex]++] = MorphEntry{morph, index};
        }
    }

    const auto same = [&](uint32 left, uint32 right) noexcept {
        const uint32 count = starts[left + 1] - starts[left];
        if (count != starts[right + 1] - starts[right]) {
            return false;
        }

        for (uint32 at = 0; at < count; ++at) {
            const MorphEntry& a = entries[starts[left] + at];
            const MorphEntry& b = entries[starts[right] + at];
            if (a.morph != b.morph) {
                return false;
            }

            const MorphTargetDelta& from = morphs[a.morph].deltas[a.delta];
            const MorphTargetDelta& to = morphs[b.morph].deltas[b.delta];
            if (from.positionDelta != to.positionDelta || from.normalDelta != to.normalDelta) {
                return false;
            }
        }

        return true;
    };
    return SplitGroups(owners, reduction.scratch, keys, same);
}

Result<void> SkinAttributes(const Reduction& reduction, Span<const uint32> owners,
                            Array<float>& values) noexcept {
    const SkinnedMeshBuildResult& base = reduction.base;
    Array<Vec3> directions(reduction.scratch);
    if (!directions.TryReserve(base.boneMap.Size()) ||
        !values.TryReserve(owners.Size() * SkinValues)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint16 bone : base.boneMap) {
        (void)directions.TryPushBack(BoneDirection(bone));
    }

    const float scale = 1.0f / static_cast<float>(base.weightTotal);
    for (const uint32 owner : owners) {
        Vec3 sum(0.0f, 0.0f, 0.0f);
        for (const BoneInfluence& influence : InfluencesOf(base, base.influences.View(), owner)) {
            if (influence.weight != 0) {
                sum = sum + directions[influence.boneIndex] *
                                (static_cast<float>(influence.weight) * scale);
            }
        }

        (void)values.TryPushBack(sum.x);
        (void)values.TryPushBack(sum.y);
        (void)values.TryPushBack(sum.z);
    }

    return Result<void>::Success();
}

// 삼각형마다 가장 큰 영향의 본이다. 세 꼭짓점이 다르면 많은 쪽, 모두 다르면 첫 꼭짓점의 것이다.
Result<void> BoneGroups(const Reduction& reduction, Span<const uint32> owners,
                        Array<uint32>& groups) noexcept {
    const Span<const uint32> indices = reduction.base.mesh.indices.View();
    if (auto reserved = groups.TryReserve(indices.Size() / 3); !reserved) {
        return reserved;
    }

    for (usize first = 0; first < indices.Size(); first += 3) {
        const uint32 a = LeadingBone(reduction.base, owners[indices[first]]);
        const uint32 b = LeadingBone(reduction.base, owners[indices[first + 1]]);
        const uint32 c = LeadingBone(reduction.base, owners[indices[first + 2]]);
        (void)groups.TryPushBack(b == c ? b : a);
    }

    return Result<void>::Success();
}

bool DifferentColors(const Vec4& a, const Vec4& b) noexcept {
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    const float w = a.w - b.w;
    return x * x + y * y + z * z + w * w > ColorEdgeThreshold * ColorEdgeThreshold;
}

// 색이 다른 두 정점을 잇는 모서리와 한 위치에 색이 여럿인 정점을 잠근다(UE bLockColorBounaries).
Result<void> LockColorBoundaries(const Reduction& reduction, WorkMesh& work) noexcept {
    const Array<Vec4>& colors = reduction.base.mesh.colors;
    if (colors.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto lockDifferent = [&](uint32 a, uint32 b) noexcept {
        if (DifferentColors(colors[work.sources[a]], colors[work.sources[b]])) {
            work.flags[a] |= MeshSimplifyVertexLocked;
            work.flags[b] |= MeshSimplifyVertexLocked;
        }
    };
    Array<uint32> shared(reduction.scratch);
    if (auto filled = Fill(shared, work.VertexCount(), NoVertex); !filled) {
        return filled;
    }

    if (auto found = FindSharedPositions(work.positions.View(), shared.View()); !found) {
        return found;
    }

    for (uint32 vertex = 0; vertex < work.VertexCount(); ++vertex) {
        lockDifferent(vertex, shared[vertex]);
    }

    for (usize first = 0; first < work.indices.Size(); first += 3) {
        const uint32* const corners = &work.indices[first];
        lockDifferent(corners[0], corners[1]);
        lockDifferent(corners[1], corners[2]);
        lockDifferent(corners[2], corners[0]);
    }

    return Result<void>::Success();
}

template <class T>
bool Contains(Span<const T> values, uint32 wanted) noexcept {
    for (const T value : values) {
        if (value == wanted) {
            return true;
        }
    }

    return false;
}

// 작업 정점마다 우선할 단계를 적는다: 우선할 본이 이끌면 1, 우선할 섹션에 들면 1을 더한다(6.8.7절
// 1). 우선할 것이 없으면 held는 빈다.
Result<void> HoldPriorityVertices(const Reduction& reduction, Span<const uint32> owners,
                                  const WorkMesh& work, Array<uint8>& held) noexcept {
    const SkinnedMeshReductionInput& input = reduction.input;
    if ((input.priorityBones.IsEmpty() && input.prioritySections.IsEmpty()) ||
        !(input.priorityWeight > 0.0f)) {
        return Result<void>::Success();
    }

    if (auto reserved = held.TryReserve(work.VertexCount()); !reserved) {
        return reserved;
    }

    for (uint32 vertex = 0; vertex < work.VertexCount(); ++vertex) {
        const uint32 bone = LeadingBone(reduction.base, owners[work.sources[vertex]]);
        const uint32 section = work.partSections[work.parts[vertex]];
        const int32 level = (Contains(input.priorityBones, bone) ? 1 : 0) +
                            (Contains(input.prioritySections, section) ? 1 : 0);
        (void)held.TryPushBack(static_cast<uint8>(level));
    }

    return Result<void>::Success();
}

// 종료 기준이 고른 목표다. 보지 않는 쪽은 지금 수다. either는 먼저 닿는 쪽에서 멈추는 기준이다.
Targets ChooseTargets(const SkeletalMeshReductionSettings& settings, const WorkMesh& work,
                      bool& either) noexcept {
    // 절대 수 기준의 비율이다(비율로는 줄이지 않는다).
    constexpr float Whole = 1.0f;
    constexpr uint32 NoLimit = NumericLimits<uint32>::Max();
    const uint32 triangles = work.TriangleCount();
    const uint32 vertices = work.distinctVertices;
    const auto forTriangles = [&](float percent, uint32 maximum) noexcept {
        return CountTarget(triangles, percent, maximum, SkinnedMeshReductionMinTriangles);
    };
    const auto forVertices = [&](float percent, uint32 maximum) noexcept {
        return CountTarget(vertices, percent, maximum, SkinnedMeshReductionMinVertices);
    };
    either = false;
    switch (settings.terminationCriterion) {
    case SkeletalMeshReductionTermination::Triangles:
        return Targets{forTriangles(settings.percentTriangles, settings.maxTrianglesFromPercent),
                       vertices};
    case SkeletalMeshReductionTermination::Vertices:
        return Targets{triangles,
                       forVertices(settings.percentVertices, settings.maxVerticesFromPercent)};
    case SkeletalMeshReductionTermination::TrianglesOrVertices:
        either = true;
        return Targets{forTriangles(settings.percentTriangles, NoLimit),
                       forVertices(settings.percentVertices, NoLimit)};
    case SkeletalMeshReductionTermination::AbsoluteTriangles:
        return Targets{forTriangles(Whole, settings.maxTriangles), vertices};
    case SkeletalMeshReductionTermination::AbsoluteVertices:
        return Targets{triangles, forVertices(Whole, settings.maxVertices)};
    case SkeletalMeshReductionTermination::AbsoluteTrianglesOrVertices:
        either = true;
        return Targets{forTriangles(Whole, settings.maxTriangles),
                       forVertices(Whole, settings.maxVertices)};
    }

    return Targets{triangles, vertices};
}

// 두 목표 가운데 먼저 닿는 쪽까지 줄인다(UE FSimplifierTerminator).
Result<void> SimplifyToEither(const Reduction& reduction, const WorkMesh& work,
                              const Targets& targets, const SimplifyOptions& options,
                              Attempt& best) noexcept {
    const Targets byTriangles{targets.triangles, work.distinctVertices};
    if (auto done = SimplifyToTargets(work, byTriangles, options, reduction.scratch, best); !done) {
        return done;
    }

    if (best.usedVertices >= targets.vertices) {
        return Result<void>::Success();
    }

    // 정점 목표에 먼저 닿았다.
    const Targets byVertices{work.TriangleCount(), targets.vertices};
    Attempt other(reduction.scratch);
    if (auto done = SimplifyToTargets(work, byVertices, options, reduction.scratch, other); !done) {
        return done;
    }

    if (other.indices.Size() > best.indices.Size()) {
        best = Move(other);
    }

    return Result<void>::Success();
}

// 모양을 줄인다. 줄일 것이 없으면 reduced가 거짓이고 out을 쓰지 않는다.
Result<void> ReduceShape(const Reduction& reduction, Picks& picks, StaticMeshBuildResult& out,
                         bool& reduced) noexcept {
    const SkeletalMeshReductionSettings& settings = reduction.input.settings;
    Allocator& scratch = reduction.scratch;
    reduced = false;
    Array<uint32> owners(scratch);
    if (auto found = FindInfluenceOwners(reduction, settings.mergeCoincidentVertexBones, owners);
        !found) {
        return found;
    }

    Array<float> attributes(scratch);
    if (auto filled = SkinAttributes(reduction, owners.View(), attributes); !filled) {
        return filled;
    }

    Array<uint32> groups(scratch);
    if (settings.enforceBoneBoundaries) {
        if (auto grouped = BoneGroups(reduction, owners.View(), groups); !grouped) {
            return grouped;
        }
    }

    Array<uint32> morphKeys(scratch);
    const bool splits = settings.remapMorphTargets && !reduction.base.morphTargets.IsEmpty();
    if (splits) {
        if (auto split = SplitByMorphs(reduction, owners.View(), morphKeys); !split) {
            return split;
        }
    }

    WorkOptions options;
    options.droppedSections = reduction.input.droppedSections;
    options.triangleGroups = groups.View();
    options.vertexKeys = splits ? morphKeys.View() : owners.View();
    options.extraAttributes = attributes.View();
    options.extraValues = SkinValues;
    options.extraWeight = SkinWeight;
    WorkMesh work(scratch);
    if (auto built = BuildWorkMesh(reduction.base.mesh, options, scratch, work); !built) {
        return built;
    }

    bool either = false;
    const Targets targets = ChooseTargets(settings, work, either);
    const bool fewerTriangles = targets.triangles < work.TriangleCount();
    const bool fewerVertices = targets.vertices < work.distinctVertices;
    if (work.indices.IsEmpty() ||
        !(either ? fewerTriangles && fewerVertices : fewerTriangles || fewerVertices)) {
        return Result<void>::Success();
    }

    if (settings.lockColorBoundaries) {
        if (auto locked = LockColorBoundaries(reduction, work); !locked) {
            return locked;
        }
    }

    Array<uint8> held(scratch);
    if (auto marked = HoldPriorityVertices(reduction, owners.View(), work, held); !marked) {
        return marked;
    }

    SimplifyOptions simplify;
    simplify.lockBorders = settings.lockEdges;
    simplify.removeSmallParts = !settings.lockEdges && !settings.lockColorBoundaries;
    simplify.heldVertices = held.View();
    simplify.holdError = reduction.input.priorityWeight;
    Attempt best(scratch);
    if (auto done = either ? SimplifyToEither(reduction, work, targets, simplify, best)
                           : SimplifyToTargets(work, targets, simplify, scratch, best);
        !done) {
        return done;
    }

    if (best.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto built = BuildResult(reduction.base.mesh, work, best, scratch, out, &picks.vertices);
        !built) {
        return built;
    }

    if (auto reserved = picks.influences.TryReserve(picks.vertices.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 vertex : picks.vertices) {
        (void)picks.influences.TryPushBack(owners[vertex]);
    }

    reduced = true;
    return Result<void>::Success();
}

// 빼는 섹션만 빼고 모양을 그대로 옮긴다. 정점은 쓰는 것만 원래 차례로 남긴다.
Result<void> CopyShape(const Reduction& reduction, Picks& picks,
                       StaticMeshBuildResult& out) noexcept {
    const StaticMeshBuildResult& base = reduction.base.mesh;
    const uint32 vertices = base.VertexCount();
    Array<uint32> mapped(reduction.scratch);
    if (!Fill(mapped, vertices, NoVertex) || !out.sections.TryReserve(base.sections.Size()) ||
        !out.indices.TryReserve(base.indices.Size()) || !picks.vertices.TryReserve(vertices)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < base.sections.Size(); ++index) {
        const MeshBuildSection& section = base.sections[index];
        for (uint32 at = 0; !DropsSection(reduction, index) && at < section.triangleCount * 3;
             ++at) {
            mapped[base.indices[section.firstIndex + at]] = 0;
        }
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        if (mapped[vertex] != NoVertex) {
            mapped[vertex] = static_cast<uint32>(picks.vertices.Size());
            (void)picks.vertices.TryPushBack(vertex);
        }
    }

    for (usize index = 0; index < base.sections.Size(); ++index) {
        const MeshBuildSection& from = base.sections[index];
        MeshBuildSection section;
        section.materialIndex = from.materialIndex;
        section.castShadow = from.castShadow;
        if (!DropsSection(reduction, index) && from.triangleCount != 0) {
            section.firstIndex = static_cast<uint32>(out.indices.Size());
            section.triangleCount = from.triangleCount;
            section.minVertex = NoVertex;
            for (uint32 at = 0; at < from.triangleCount * 3; ++at) {
                const uint32 vertex = mapped[base.indices[from.firstIndex + at]];
                section.minVertex = math::Min(section.minVertex, vertex);
                section.maxVertex = math::Max(section.maxVertex, vertex);
                (void)out.indices.TryPushBack(vertex);
            }
        }

        (void)out.sections.TryPushBack(section);
    }

    const usize kept = picks.vertices.Size();
    out.texCoordChannels = base.texCoordChannels;
    if (!out.positions.TryReserve(kept) || !out.normals.TryReserve(kept) ||
        !out.tangents.TryReserve(kept) || !out.binormalSigns.TryReserve(kept) ||
        !out.texCoords.TryReserve(kept * base.texCoordChannels) ||
        !out.colors.TryReserve(base.colors.IsEmpty() ? 0 : kept) ||
        !picks.influences.TryAppend(picks.vertices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 vertex : picks.vertices) {
        (void)out.positions.TryPushBack(base.positions[vertex]);
        (void)out.normals.TryPushBack(base.normals[vertex]);
        (void)out.tangents.TryPushBack(base.tangents[vertex]);
        (void)out.binormalSigns.TryPushBack(base.binormalSigns[vertex]);
        if (!base.colors.IsEmpty()) {
            (void)out.colors.TryPushBack(base.colors[vertex]);
        }
    }

    for (uint32 channel = 0; channel < base.texCoordChannels; ++channel) {
        for (const uint32 vertex : picks.vertices) {
            (void)out.texCoords.TryPushBack(
                base.texCoords[static_cast<usize>(channel) * vertices + vertex]);
        }
    }

    out.bounds =
        mesh_build::ComputeBounds(out.positions.View(), Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 0.0));
    return Result<void>::Success();
}

// 남은 정점의 morph 값을 옮긴다. 값이 하나도 남지 않은 morph도 이름을 찾을 수 있게 남긴다.
Result<void> CopyMorphTargets(const Reduction& reduction, Span<const uint32> sources,
                              SkinnedMeshBuildResult& out) noexcept {
    Array<uint32> deltaOf(reduction.scratch);
    if (auto filled = Fill(deltaOf, reduction.base.mesh.VertexCount(), NoVertex); !filled) {
        return filled;
    }

    for (const MorphTargetBuild& morph : reduction.base.morphTargets) {
        MorphTargetBuild written(out.morphTargets.GetAllocator());
        written.positionAttribute = morph.positionAttribute;
        written.normalAttribute = morph.normalAttribute;
        for (usize index = 0; index < morph.deltas.Size(); ++index) {
            deltaOf[morph.deltas[index].vertex] = static_cast<uint32>(index);
        }

        for (usize vertex = 0; vertex < sources.Size(); ++vertex) {
            const uint32 index = deltaOf[sources[vertex]];
            if (index == NoVertex) {
                continue;
            }

            MorphTargetDelta delta = morph.deltas[index];
            delta.vertex = static_cast<uint32>(vertex);
            if (auto pushed = written.deltas.TryPushBack(delta); !pushed) {
                return Result<void>::Failure(pushed.Error());
            }
        }

        for (const MorphTargetDelta& delta : morph.deltas) {
            deltaOf[delta.vertex] = NoVertex;
        }

        if (auto pushed = out.morphTargets.TryPushBack(Move(written)); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> Reduce(const Reduction& reduction, SkinnedMeshBuildResult& out) noexcept {
    const SkinnedMeshBuildResult& base = reduction.base;
    const SkeletalMeshReductionSettings& settings = reduction.input.settings;
    Picks picks(reduction.scratch);
    bool reduced = false;
    if (IsSkeletalMeshReductionActive(settings, base.mesh.VertexCount(),
                                      static_cast<uint32>(base.mesh.indices.Size() / 3))) {
        if (auto done = ReduceShape(reduction, picks, out.mesh, reduced); !done) {
            return done;
        }
    }

    if (!reduced) {
        if (auto copied = CopyShape(reduction, picks, out.mesh); !copied) {
            return copied;
        }
    }

    const auto limit = static_cast<uint32>(math::Clamp(
        settings.maxBonesPerVertex, int32{1}, static_cast<int32>(MeshCookedInfluencesHigh)));
    if (auto rebuilt = skin_influences::RebuildInfluences(base, picks.influences.View(), {}, limit,
                                                          reduction.scratch, out);
        !rebuilt) {
        return rebuilt;
    }

    if (!out.requiredBones.TryAppend(base.requiredBones.View()) ||
        !out.inverseBindMatrices.TryAppend(base.inverseBindMatrices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return settings.remapMorphTargets ? CopyMorphTargets(reduction, picks.vertices.View(), out)
                                      : Result<void>::Success();
}

struct Job {
    const SkinnedMeshReductionInput* input = nullptr;
    Allocator* scratch = nullptr;
    SkinnedMeshBuildResult* out = nullptr;
    Result<void> status = Result<void>::Success();
};

} // namespace skinned_mesh_reduction

} // namespace

Result<void> ReduceSkinnedMeshLod(const SkinnedMeshReductionInput& input,
                                  SkinnedMeshBuildResult& out) noexcept {
    if (input.base == nullptr || input.base == &out ||
        !mesh_reduction::ValidBase(input.base->mesh) || !skin_influences::ValidSkin(*input.base) ||
        (!input.droppedSections.IsEmpty() &&
         input.droppedSections.Size() != input.base->mesh.sections.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.influences.GetAllocator();
    SkinnedMeshBuildResult result(allocator);
    skinned_mesh_reduction::Job job;
    job.input = &input;
    job.scratch = input.scratch != nullptr ? input.scratch : &allocator;
    job.out = &result;
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& reduce = *static_cast<skinned_mesh_reduction::Job*>(context);
            const skinned_mesh_reduction::Reduction reduction{*reduce.input, *reduce.input->base,
                                                              *reduce.scratch};
            reduce.status = skinned_mesh_reduction::Reduce(reduction, *reduce.out);
        },
        &job);
    if (!job.status) {
        return Result<void>::Failure(job.status.Error());
    }

    out = Move(result);
    return Result<void>::Success();
}

} // namespace rocks
