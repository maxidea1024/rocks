#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Renderer/InstanceRun.h>

namespace rocks::instance_run_test {

// 인스턴스 하나다.
struct Drawn {
    uint32 row = 0;
    uint32 payload = 0;
    uint32 mask = 0;

    bool operator==(const Drawn&) const noexcept = default;
};

// 셰이더(Scene/InstanceRuns.rsh)처럼 편다. 묶음의 모양을 확인하며 인스턴스를 넣은 차례로 out 뒤에
// 붙인다. 모양이 틀리거나 할당에 실패하면 거짓이다.
//
// 사용 예:
//   Array<Drawn> found(allocator);
//   REQUIRE(Expand(batcher.Batches(), batcher.Runs(), found));
inline bool Expand(Span<const uint32> batches, Span<const render::InstanceRun> runs,
                   Array<Drawn>& out) noexcept {
    usize next = 0;
    for (usize number = 0; number < batches.Size(); ++number) {
        const uint32 count = batches[number] & render::InstanceRun::CountMask;
        if (batches[number] >> render::InstanceRun::CountBits != next || count == 0 ||
            count > runs.Size() - next) {
            return false;
        }

        uint32 filled = 0;
        for (const render::InstanceRun& run : runs.Slice(next, count)) {
            if (run.Count() == 0 || run.Prefix() != filled) {
                return false;
            }

            for (uint32 index = 0; index < run.Count(); ++index) {
                if (!out.TryPushBack(Drawn{run.FirstRow() + index, run.Payload(), run.mask})) {
                    return false;
                }
            }

            filled += run.Count();
        }

        next += count;
        const bool last = number + 1 == batches.Size();
        if (filled > render::InstanceRun::BatchSize ||
            (!last && filled != render::InstanceRun::BatchSize)) {
            return false;
        }
    }

    return next == runs.Size();
}

} // namespace rocks::instance_run_test
