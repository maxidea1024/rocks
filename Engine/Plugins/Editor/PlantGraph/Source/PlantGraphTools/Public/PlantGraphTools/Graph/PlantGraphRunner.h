#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantValue.h>
#include <PlantGraphTools/Graph/PlantValueCache.h>
#include <Task/WorkerScheduler.h>

// 계획을 계산한다(Docs/Design/Foliage 15.5절). 앞의 결과를 기억해, 설정 하나를 바꾸면 그 노드와
// 뒤의 노드만 다시 계산한다. 고른 노드의 결과를 기억하고 있으면 그 앞은 보지도 않는다.
//
// 사용 예:
//   PlantGraphRunner runner(allocator);
//   PlantGraphRunner::Output output(allocator);
//   if (auto ran = runner.Run(plan, cancel, output); !ran) { ... output.problems ... }
//   const PlantSkeleton& skeleton = output.values[0].Skeleton();
//
// 스레드: 아무 스레드에서나 부르되 한 번에 하나다. 수명: allocator는 이 값과 결과보다 오래 살고
// 아무 스레드에서나 부를 수 있어야 한다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantGraphRunner {
public:
    struct Output {
        explicit Output(Allocator& allocator) noexcept : values(allocator), problems(allocator) {
        }

        // 계획의 Targets 차례다. 실패하면 비었다.
        Array<PlantValue> values;
        // 계획의 노드 차례의 경고들이고, 노드가 계산할 수 없어 실패했으면 끝에 그 까닭이 있다.
        // 기억한 결과를 쓴 노드의 경고도 든다.
        Array<PlantGraphProblem> problems;
        // 기억한 결과를 쓰지 않고 계산한 노드의 수다.
        uint32 computedSteps = 0;
    };

    // 결과를 기억하는 바이트의 기본 상한이다.
    static constexpr usize DefaultCacheBytes = static_cast<usize>(256) * 1024 * 1024;

    explicit PlantGraphRunner(Allocator& allocator, usize cacheBytes = DefaultCacheBytes) noexcept;

    // scheduler가 있으면 노드가 일을 나눈다. 결과는 같다. 오류: 노드가 계산할 수 없으면
    // InvalidArgument와 output.problems, 취소면 Cancelled, 할당 실패.
    Result<void> Run(const PlantGraphPlan& plan, const CancelToken& cancel, Output& output,
                     WorkerScheduler* scheduler = nullptr) noexcept;

    // 기억한 결과를 버린다.
    void ClearCache() noexcept {
        cache_.Clear();
    }

private:
    Allocator& allocator_;
    PlantValueCache cache_;
};

} // namespace rocks::plant
