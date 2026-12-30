#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Clock.h>

namespace rocks::pose_bench {

// 한 번에 걸린 마이크로초다. 다른 일이 컴퓨터를 쓰면 가운데 값은 커지지만 가장 작은 값은 거의
// 그대로다.
struct BenchTiming {
    double minimum = 0.0;
    double median = 0.0;
};

// work(회차)를 rounds번 부르고 하나의 값(count로 나눈 시간)을 구한다. work는 한 번에 count개를
// 한다.
template <class Work>
BenchTiming Measure(Allocator& allocator, uint32 rounds, uint64 count, Work&& work) noexcept {
    Array<double> samples(allocator);
    for (uint32 round = 0; round < rounds; ++round) {
        const uint64 start = platform::MonotonicNanoseconds();
        work(round);
        const uint64 elapsed = platform::MonotonicNanoseconds() - start;
        const double each = static_cast<double>(elapsed) * 1.0e-3 / static_cast<double>(count);
        // 끼워 넣어 작은 것부터 둔다.
        if (!samples.TryPushBack(each)) {
            return {};
        }

        for (usize at = samples.Size() - 1; at > 0 && samples[at] < samples[at - 1]; --at) {
            const double moved = samples[at];
            samples[at] = samples[at - 1];
            samples[at - 1] = moved;
        }
    }

    return samples.IsEmpty() ? BenchTiming{} : BenchTiming{samples[0], samples[samples.Size() / 2]};
}

} // namespace rocks::pose_bench
