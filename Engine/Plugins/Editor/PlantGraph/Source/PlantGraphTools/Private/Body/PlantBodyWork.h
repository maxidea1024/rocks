#pragma once

#include <Core/CancelToken.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <Task/ParallelFor.h>

// 나무의 몸을 만드는 단계들이 함께 쓰는 것이다(Docs/Design/Foliage 17장).
namespace rocks::plant {

inline constexpr float MetersPerCentimeter = 0.01f;

// 일을 나눌 곳과 취소다.
struct PlantBodyWork {
    Allocator& allocator;
    WorkerScheduler* scheduler;
    const CancelToken& cancel;

    // body(begin, end)를 나눠 부른다. batch개마다 먼저 취소를 본다. body는 ErrorCode를 낸다.
    template <class Body>
    Result<void> ForEach(usize count, usize batch, const Body& body) const noexcept {
        // worker가 받는 몫은 batch보다 훨씬 클 수 있다.
        auto run = [this, batch, &body](usize begin, usize end) noexcept -> ErrorCode {
            for (usize at = begin; at < end; at += batch) {
                const ErrorCode error = cancel.IsCancellationRequested()
                                            ? ErrorCode::Cancelled
                                            : body(at, end - at < batch ? end : at + batch);
                if (error != ErrorCode::None) {
                    return error;
                }
            }

            return ErrorCode::None;
        };
        if (scheduler != nullptr) {
            return ParallelFor(*scheduler, allocator, count, run,
                               ParallelForOptions{.minBatchSize = batch});
        }

        const ErrorCode error = run(0, count);
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }
};

// 가지의 점 가운데 그 가지의 것이 시작하는 자리다. 줄기가 아니면 첫 점은 부모의 것이다.
inline usize FirstOwnPoint(const PlantBranch& branch) noexcept {
    return branch.IsTrunk() ? 0 : 1;
}

// 가지의 끝눈이 적은 세대다(UE의 Bud Hierarchy). 둘로 갈라진 줄기는 양쪽이 모두 1이다. 성장 자료가
// 없으면 가지의 세대다.
inline uint32 TipGeneration(const PlantSkeleton& skeleton, const PlantBranch& branch) noexcept {
    if (!skeleton.HasGrowth()) {
        return branch.generation;
    }

    const Span<const uint32> points = skeleton.PointsOf(branch);
    const int32 generation = skeleton.growth[points[points.Size() - 1]].development.generation;
    return generation > 1 ? static_cast<uint32>(generation) : 1;
}

} // namespace rocks::plant
