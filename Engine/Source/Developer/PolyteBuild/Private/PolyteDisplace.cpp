#include <PolyteBuild/PolyteDisplace.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Task/ParallelFor.h>

#include "PolyteSourceInput.h"
#include "PolyteSplitSearch.h"

namespace rocks {

namespace {

namespace polyte_displace {

using namespace polyte_build;

// 목표보다 이만큼 성기게 나눈다. 나머지는 계층을 자르면서 고른다(UE).
constexpr float TessellationErrorScale = 1.5f;
// 삼각형 하나를 보는 일이 가벼워 여럿을 묶어 나눈다(UE).
constexpr usize SearchBatchSize = 32;

class Displacer {
public:
    Displacer(const PolyteDisplaceInput& input, Allocator& scratch, PolyteFallbackMesh& out,
              PolyteDisplaceStats& stats) noexcept
        : input_(input), scratch_(scratch), out_(out), stats_(stats), mesh_(scratch),
          current_(scratch) {
    }

    Result<void> Run() noexcept {
        if (auto loaded = Load(); !loaded) {
            return loaded;
        }

        while (!mesh_.queue.IsEmpty()) {
            // 삼각형 번호 차례로 나눈다. 번호는 스레드와 상관없이 정해지므로 결과도 같다.
            Array<uint32> kept = Move(current_);
            current_ = Move(mesh_.queue);
            mesh_.queue = Move(kept);
            mesh_.queue.Clear();
            current_.Sort();
            if (auto found = Search(); !found) {
                return found;
            }

            for (const uint32 triangle : current_) {
                // 앞의 나누기가 이 삼각형을 바꿨으면 다음 판에 다시 본다.
                if (mesh_.states[triangle] != SplitState::Pending) {
                    continue;
                }

                if (mesh_.work.TriangleCount() + 2 > input_.maxTriangles) {
                    stats_.truncated = true;
                    return Finish();
                }

                if (auto split = mesh_.Split(triangle); !split) {
                    return split;
                }
            }
        }

        return Finish();
    }

private:
    Result<void> Load() noexcept {
        Array<float> attributes(scratch_);
        WorkSource source;
        source.format = ChooseSourceFormat(input_.vertices, !input_.vertices.tangents.IsEmpty());
        if (auto gathered = GatherAttributes(input_.vertices, source.format, attributes);
            !gathered) {
            return gathered;
        }

        source.positions = input_.vertices.positions;
        source.attributes = attributes.View();
        source.indices = input_.indices;
        source.triangleSections = input_.triangleSections;
        if (auto built = BuildWorkMesh(source, mesh_.work); !built) {
            return built;
        }

        stats_.targetError = TargetError();
        return mesh_.Prepare(input_.maps, source.format.UvAt(input_.texCoordChannel));
    }

    // 계층의 상대 오차(PolyteRelativeErrorUnit)와 같은 식을 밀기 전 메시로 구한다.
    float TargetError() const noexcept {
        const WorkMesh& work = mesh_.work;
        if (work.positions.IsEmpty()) {
            return 0.0f;
        }

        double area = 0.0;
        for (usize first = 0; first < work.indices.Size(); first += 3) {
            area +=
                static_cast<double>(TriangleArea(mesh_.Position(static_cast<uint32>(first)),
                                                 mesh_.Position(static_cast<uint32>(first + 1)),
                                                 mesh_.Position(static_cast<uint32>(first + 2))));
        }

        Vec3 low = work.positions[0];
        Vec3 high = low;
        for (const Vec3& position : work.positions) {
            low = ComponentMin(low, position);
            high = ComponentMax(high, position);
        }

        const Vec3d size = Vec3d(high) - Vec3d(low);
        const double box = 2.0 * (size.x * size.y + size.y * size.z + size.z * size.x);
        return input_.relativeError * TessellationErrorScale * 0.01f *
               static_cast<float>(math::Sqrt(math::Min(area * 2.0, box)));
    }

    Result<void> Search() noexcept {
        struct Batch {
            Displacer* displacer = nullptr;
            usize begin = 0;
            usize end = 0;
            ErrorCode error = ErrorCode::None;
        };

        const auto search = [&](usize begin, usize end) noexcept -> ErrorCode {
            Batch batch{this, begin, end};
            platform::RunWithDeterministicFloatingPoint(
                [](void* context) noexcept {
                    Batch& job = *static_cast<Batch*>(context);
                    job.error = job.displacer->SearchRange(job.begin, job.end);
                },
                &batch);
            return batch.error;
        };
        if (input_.scheduler != nullptr) {
            ParallelForOptions options;
            options.minBatchSize = SearchBatchSize;
            return ParallelFor(*input_.scheduler, scratch_, current_.Size(), search, options);
        }

        const ErrorCode error = search(0, current_.Size());
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    // 삼각형마다 제 칸(states·splits)만 쓰므로 여러 스레드가 함께 부른다.
    ErrorCode SearchRange(usize begin, usize end) noexcept {
        SplitSearch search(mesh_, stats_.targetError, scratch_);
        for (usize index = begin; index < end; ++index) {
            const uint32 triangle = current_[index];
            auto found = search.Find(triangle, mesh_.splits[triangle]);
            if (!found) {
                return found.Error();
            }

            mesh_.states[triangle] = found.Value() ? SplitState::Pending : SplitState::Settled;
        }

        return ErrorCode::None;
    }

    // 자리가 같은 정점의 변위를 평균해 민다. 경계의 양쪽 그림이 다른 높이를 주어도 틈이 없다.
    Result<void> MoveVertices() noexcept {
        WorkMesh& work = mesh_.work;
        const usize vertices = work.positions.Size();
        Array<uint32> places(scratch_);
        Array<Vec3d> sums(scratch_);
        Array<uint32> counts(scratch_);
        if (!places.TryResize(vertices) || !sums.TryResize(vertices) ||
            !counts.TryResize(vertices)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto found = FindSharedPositions(work.positions.View(), places.View()); !found) {
            return found;
        }

        for (usize vertex = 0; vertex < vertices; ++vertex) {
            sums[places[vertex]] += Vec3d(mesh_.displacements[vertex]);
            ++counts[places[vertex]];
        }

        for (usize vertex = 0; vertex < vertices; ++vertex) {
            const uint32 place = places[vertex];
            const Vec3d moved =
                Vec3d(work.positions[vertex]) + sums[place] / static_cast<double>(counts[place]);
            work.positions[vertex] = Vec3(moved);
        }

        return Result<void>::Success();
    }

    void NormalizeAttributes() noexcept {
        WorkMesh& work = mesh_.work;
        const usize stride = work.format.Stride();
        const auto normalize = [](float* values) noexcept {
            const Vec3 direction(values[0], values[1], values[2]);
            const float length = direction.Length();
            if (length > 0.0f) {
                values[0] = direction.x / length;
                values[1] = direction.y / length;
                values[2] = direction.z / length;
            }
        };
        for (usize vertex = 0; vertex < work.positions.Size(); ++vertex) {
            float* const values = work.attributes.Data() + vertex * stride;
            normalize(values + PolyteVertexFormat::NormalAt);
            if (work.format.tangents) {
                float* const tangent = values + PolyteVertexFormat::TangentAt;
                normalize(tangent);
                tangent[3] = tangent[3] < 0.0f ? -1.0f : 1.0f;
            }
        }
    }

    // 삼각형을 섹션마다 모은다. 섹션 안의 차례는 그대로다.
    Result<void> Emit() noexcept {
        WorkMesh& work = mesh_.work;
        const uint32 triangles = work.TriangleCount();
        uint32 sectionCount = 0;
        for (const uint16 section : mesh_.sections) {
            sectionCount = math::Max(sectionCount, uint32{section} + 1);
        }

        Array<uint32> starts(scratch_);
        if (!starts.TryResize(usize{sectionCount} + 1) ||
            !out_.indices.TryResize(work.indices.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const uint16 section : mesh_.sections) {
            ++starts[usize{section} + 1];
        }

        for (uint32 section = 0; section < sectionCount; ++section) {
            const uint32 count = starts[section + 1];
            starts[section + 1] += starts[section];
            if (count != 0 && !out_.sections.TryPushBack(
                                  PolyteFallbackSection{section, starts[section] * 3, count})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (uint32 triangle = 0; triangle < triangles; ++triangle) {
            const uint32 place = starts[mesh_.sections[triangle]]++;
            for (uint32 corner = 0; corner < 3; ++corner) {
                out_.indices[usize{place} * 3 + corner] = work.indices[triangle * 3 + corner];
            }
        }

        out_.format = work.format;
        if (!out_.positions.TryAppend(work.positions.View()) ||
            !out_.attributes.TryAppend(work.attributes.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<void> Finish() noexcept {
        if (auto moved = MoveVertices(); !moved) {
            return moved;
        }

        NormalizeAttributes();
        return Emit();
    }

    const PolyteDisplaceInput& input_;
    Allocator& scratch_;
    PolyteFallbackMesh& out_;
    PolyteDisplaceStats& stats_;
    SplitMesh mesh_;
    // 이번 판에 볼 삼각형이다.
    Array<uint32> current_;
};

struct DisplaceJob {
    Displacer* displacer = nullptr;
    ErrorCode error = ErrorCode::None;
};

} // namespace polyte_displace

} // namespace

Result<void> DisplacePolyteMesh(const PolyteDisplaceInput& input, PolyteFallbackMesh& out,
                                PolyteDisplaceStats* stats) noexcept {
    if (!(input.relativeError > 0.0f) || !math::IsFinite(input.relativeError) ||
        input.vertices.influencesPerVertex != 0 ||
        input.texCoordChannel >= input.vertices.texCoordChannels ||
        !polyte_build::ValidSource(input.vertices, input.indices, input.triangleSections,
                                   !input.vertices.tangents.IsEmpty())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.positions.GetAllocator();
    PolyteFallbackMesh built(allocator);
    PolyteDisplaceStats counted;
    polyte_displace::Displacer displacer(
        input, input.scratch != nullptr ? *input.scratch : allocator, built, counted);
    polyte_displace::DisplaceJob job{&displacer};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<polyte_displace::DisplaceJob*>(context);
            auto done = run.displacer->Run();
            run.error = done ? ErrorCode::None : done.Error();
        },
        &job);
    if (job.error != ErrorCode::None) {
        return Result<void>::Failure(job.error);
    }

    out = Move(built);
    if (stats != nullptr) {
        *stats = counted;
    }

    return Result<void>::Success();
}

} // namespace rocks
