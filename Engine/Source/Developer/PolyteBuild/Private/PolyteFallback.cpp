#include <PolyteBuild/PolyteFallback.h>

#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshSimplify.h>
#include <Platform/FloatingPointEnvironment.h>
#include <PolyteBuild/PolyteCut.h>

#include "PolyteAreaKeeping.h"
#include "PolyteAttachedRoots.h"
#include "PolyteClusterAppend.h"
#include "PolyteMergedReduction.h"
#include "PolyteWorkMesh.h"

namespace rocks {

namespace {

namespace polyte_fallback {

using namespace polyte_build;

// 목표보다 이만큼 자세한 절단면에서 줄이기 시작한다(UE).
constexpr uint32 ExtraTriangles = 4096;
// 오차 목표만 있을 때 이보다 적게 줄이지 않는다(UE).
constexpr uint32 ErrorModeMinTriangles = 256;
constexpr uint32 NoVertex = NumericLimits<uint32>::Max();

struct Targets {
    uint32 triangles = 0;
    float error = 0.0f;
};

// 줄이는 중인 메시다.
struct Reduced {
    explicit Reduced(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator) {
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    float error = 0.0f;
};

// target까지 한 번 줄인다. removeSmallParts면 떨어진 작은 조각을 먼저 없앤다.
Result<void> SimplifyOnce(const WorkMesh& work, const ReductionWeights& weights,
                          Span<const uint8> flags, uint32 target, float maxError,
                          bool removeSmallParts, Reduced& out) noexcept {
    out.positions.Clear();
    out.attributes.Clear();
    out.indices.Clear();
    out.error = 0.0f;
    if (!out.positions.TryAppend(work.positions.View()) ||
        !out.attributes.TryAppend(work.attributes.View()) ||
        !out.indices.TryAppend(work.indices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (target >= work.TriangleCount()) {
        return Result<void>::Success();
    }

    MeshSimplifyInput input;
    input.positions = out.positions.View();
    input.attributes = out.attributes.View();
    input.attributeWeights = Span<const float>(weights.values, work.format.AttributeCount());
    input.attributeStride = work.format.Stride();
    input.vertexFlags = flags;
    input.indices = out.indices.View();
    input.targetTriangles = target;
    input.maxError = maxError;
    input.mode = MeshSimplifyMode::CrossSeams;
    input.removeSmallParts = removeSmallParts;
    input.keepLargestPart = removeSmallParts;
    auto reduced = SimplifyMesh(input);
    if (!reduced) {
        return Result<void>::Failure(reduced.Error());
    }

    out.error = reduced.Value().error;
    return out.indices.TryResize(static_cast<usize>(reduced.Value().triangleCount) * 3);
}

// target까지 줄인다. 떨어진 조각은 크기의 한도를 키워 가며 없애므로, 잎사귀 카드처럼 크기가 비슷한
// 조각이 많으면 한도 하나에서 거의 모두 없어진다. 이때는 조각을 하나씩 접어 목표에서 멈춘다.
Result<void> SimplifyTo(const WorkMesh& work, const ReductionWeights& weights,
                        Span<const uint8> flags, uint32 target, float maxError,
                        Reduced& out) noexcept {
    if (auto done = SimplifyOnce(work, weights, flags, target, maxError, true, out); !done) {
        return done;
    }

    const usize kept = out.indices.Size() / 3;
    if (target >= work.TriangleCount() || kept >= target / 2) {
        return Result<void>::Success();
    }

    Reduced folded(out.positions.GetAllocator());
    if (auto done = SimplifyOnce(work, weights, flags, target, maxError, false, folded); !done) {
        return done;
    }

    const usize triangles = folded.indices.Size() / 3;
    if (triangles > kept && triangles <= target) {
        out = Move(folded);
    }

    return Result<void>::Success();
}

// 두 목표를 모두 채울 때까지 줄인다.
Result<void> SimplifyWithFlags(const WorkMesh& work, const ReductionWeights& weights,
                               Span<const uint8> flags, const Targets& targets,
                               Reduced& out) noexcept {
    const uint32 minimum = math::Min(targets.triangles, ErrorModeMinTriangles);
    const bool byError = targets.error > 0.0f && minimum < work.TriangleCount();
    if (auto done = SimplifyTo(work, weights, flags, byError ? minimum : work.TriangleCount(),
                               byError ? targets.error : NumericLimits<float>::Max(), out);
        !done) {
        return done;
    }

    return out.indices.Size() / 3 <= targets.triangles
               ? Result<void>::Success()
               : SimplifyTo(work, weights, flags, targets.triangles, NumericLimits<float>::Max(),
                            out);
}

// 두 목표를 채우되, 많이 나빠지지 않으면 UV 이음매를 지킨다(2.2절).
Result<void> SimplifyToTargets(const WorkMesh& work, const ReductionWeights& weights,
                               const Targets& targets, Allocator& scratch, Reduced& out) noexcept {
    if (auto done = SimplifyWithFlags(work, weights, work.flags.View(), targets, out);
        !done || !work.hasUvSeams) {
        return done;
    }

    Reduced kept(scratch);
    if (auto done = SimplifyWithFlags(work, weights, work.uvSeamFlags.View(), targets, kept);
        !done) {
        return done;
    }

    const bool accepted = out.indices.IsEmpty() || (kept.indices.Size() / 3 <= targets.triangles &&
                                                    AcceptsUvSeams(work, kept.error, out.error));
    if (!kept.indices.IsEmpty() && accepted) {
        out = Move(kept);
    }

    return Result<void>::Success();
}

// 줄인 메시를 섹션 차례로 옮긴다. 쓰이지 않는 정점은 뺀다.
Result<void> WriteSections(const WorkMesh& work, uint32 sectionCount, const Reduced& reduced,
                           Allocator& scratch, PolyteFallbackMesh& out) noexcept {
    const usize triangles = reduced.indices.Size() / 3;
    const usize stride = work.format.Stride();
    // 섹션마다 모은 삼각형이다. 차례는 축소 결과 그대로다.
    Array<uint32> starts(scratch);
    Array<uint32> ordered(scratch);
    Array<uint32> mapped(scratch);
    Array<uint32> mappedSection(scratch);
    if (!FillArray(starts, static_cast<usize>(sectionCount) + 2, 0u) ||
        !FillArray(ordered, triangles, 0u) || !FillArray(mapped, work.VertexCount(), NoVertex) ||
        !FillArray(mappedSection, work.VertexCount(), NoVertex) ||
        !out.indices.TryReserve(reduced.indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 두 칸 뒤에 세어 두면 나눠 담은 뒤 starts[섹션]이 그 섹션의 처음이 된다.
    for (usize triangle = 0; triangle < triangles; ++triangle) {
        ++starts[TriangleSection(work, &reduced.indices[triangle * 3]) + 2];
    }

    for (usize section = 2; section < starts.Size(); ++section) {
        starts[section] += starts[section - 1];
    }

    for (usize triangle = 0; triangle < triangles; ++triangle) {
        ordered[starts[TriangleSection(work, &reduced.indices[triangle * 3]) + 1]++] =
            static_cast<uint32>(triangle);
    }

    for (uint32 section = 0; section < sectionCount; ++section) {
        PolyteFallbackSection written;
        written.section = section;
        written.firstIndex = static_cast<uint32>(out.indices.Size());
        written.triangleCount = starts[section + 1] - starts[section];
        if (written.triangleCount == 0) {
            continue;
        }

        for (uint32 at = starts[section]; at < starts[section + 1]; ++at) {
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = reduced.indices[static_cast<usize>(ordered[at]) * 3 + corner];
                if (mappedSection[vertex] != section) {
                    mappedSection[vertex] = section;
                    mapped[vertex] = static_cast<uint32>(out.positions.Size());
                    if (!out.positions.TryPushBack(reduced.positions[vertex]) ||
                        !out.attributes.TryAppend(
                            reduced.attributes.View().Slice(vertex * stride, stride))) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }

                (void)out.indices.TryPushBack(mapped[vertex]);
            }
        }

        if (auto added = out.sections.TryPushBack(written); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 절단면의 cluster를 메시 하나로 합친다. 붙임의 것은 놓인 자리로 옮긴다.
Result<void> MergeCut(const PolyteDag& dag, const PolyteCut& cut, Allocator& scratch,
                      WorkMesh& work) noexcept {
    if (dag.attachments.IsEmpty()) {
        return MergePolyteClusters(dag.set, cut.clusters.View(), {}, work);
    }

    PolyteClusterSet set(scratch);
    set.format = dag.set.format;
    Array<uint32> clusters(scratch);
    for (usize index = 0; index < cut.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[cut.clusters[index]];
        const uint32 number = cut.attachments[index];
        const auto appended =
            number == PolyteNoAttachment
                ? AppendCluster(dag.set, cluster, set)
                : AppendPlacedCluster(dag.set, cluster, dag.attachments[number],
                                      Placement(dag.attachments[number].transform), set);
        if (!appended || !clusters.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return MergePolyteClusters(set, clusters.View(), {}, work);
}

uint32 CountSections(const WorkMesh& work) noexcept {
    uint32 count = 0;
    for (uint32 vertex = 0; vertex < work.VertexCount(); ++vertex) {
        count = math::Max(count, work.Section(vertex) + 1);
    }

    return count;
}

Result<void> Expand(const PolyteDag& dag, const PolyteCutTarget& target, Allocator& scratch,
                    PolyteFallbackMesh& out) noexcept {
    out.format = dag.set.format;
    PolyteCut cut(scratch);
    if (auto found = FindPolyteCut(dag, target, cut); !found) {
        return found;
    }

    WorkMesh work(scratch);
    if (auto merged = MergeCut(dag, cut, scratch, work); !merged) {
        return merged;
    }

    out.error = cut.error;
    Reduced all(scratch);
    if (!all.positions.TryAppend(work.positions.View()) ||
        !all.attributes.TryAppend(work.attributes.View()) ||
        !all.indices.TryAppend(work.indices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return WriteSections(work, CountSections(work), all, scratch, out);
}

Result<void> Build(const PolyteDag& dag, const PolyteFallbackSettings& settings, Allocator& scratch,
                   PolyteFallbackMesh& out) noexcept {
    out.format = dag.set.format;
    Targets targets;
    targets.triangles = math::Max(settings.targetTriangles, PolyteFallbackMinTriangles);
    targets.error = settings.targetError;
    PolyteCutTarget cutTarget;
    cutTarget.triangles = targets.triangles;
    cutTarget.error = targets.error;
    cutTarget.extraTriangles = ExtraTriangles;
    PolyteCut cut(scratch);
    if (auto found = FindPolyteCut(dag, cutTarget, cut); !found) {
        return found;
    }

    WorkMesh work(scratch);
    if (auto merged = MergeCut(dag, cut, scratch, work); !merged) {
        return merged;
    }

    if (work.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    const uint32 sectionCount = CountSections(work);
    Reduced reduced(scratch);
    const ReductionWeights weights = ChooseReductionWeights(work, settings.lerpUvs);
    if (auto done = SimplifyToTargets(work, weights, targets, scratch, reduced); !done) {
        return done;
    }

    if (settings.preserveArea) {
        Array<double> areas(scratch);
        if (auto filled = FillArray(areas, sectionCount, 0.0); !filled) {
            return filled;
        }

        AddSectionAreas(work, work.positions.View(), work.indices.View(), areas.View());
        if (auto widened = WidenOpenBorders(work, areas.View(), reduced.positions.View(),
                                            reduced.indices.View());
            !widened) {
            return widened;
        }
    }

    CorrectReducedAttributes(work, reduced.attributes.View());
    out.error = math::Max(cut.error, reduced.error);
    return WriteSections(work, sectionCount, reduced, scratch, out);
}

// settings가 있으면 줄이고 target이 있으면 펼치기만 한다.
struct Job {
    const PolyteDag* dag = nullptr;
    const PolyteFallbackSettings* settings = nullptr;
    const PolyteCutTarget* target = nullptr;
    Allocator* scratch = nullptr;
    PolyteFallbackMesh* out = nullptr;
    Result<void> status = Result<void>::Success();
};

// job을 정해진 부동소수점 환경에서 하고, 성공하면 out을 바꾼다.
Result<void> RunJob(Job& job, PolyteFallbackMesh& out) noexcept {
    PolyteFallbackMesh result(out.positions.GetAllocator());
    job.out = &result;
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<Job*>(context);
            Allocator& scratch =
                run.scratch != nullptr ? *run.scratch : run.out->positions.GetAllocator();
            run.status = run.settings != nullptr ? Build(*run.dag, *run.settings, scratch, *run.out)
                                                 : Expand(*run.dag, *run.target, scratch, *run.out);
        },
        &job);
    if (job.status) {
        out = Move(result);
    }

    return Move(job.status);
}

} // namespace polyte_fallback

} // namespace

Result<void> BuildPolyteFallback(const PolyteDag& dag, const PolyteFallbackSettings& settings,
                                 PolyteFallbackMesh& out) noexcept {
    polyte_fallback::Job job;
    job.dag = &dag;
    job.settings = &settings;
    job.scratch = settings.scratch;
    return polyte_fallback::RunJob(job, out);
}

Result<void> ExpandPolyteMesh(const PolyteDag& dag, const PolyteCutTarget& target,
                              Allocator* scratch, PolyteFallbackMesh& out) noexcept {
    polyte_fallback::Job job;
    job.dag = &dag;
    job.target = &target;
    job.scratch = scratch;
    return polyte_fallback::RunJob(job, out);
}

} // namespace rocks
