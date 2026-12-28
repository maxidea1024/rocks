#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <Core/Containers/Span.h>

namespace rocks::rig_nodes {

// 노드가 임시 배열 둘을 함께 쓸 때 context의 Scratch 하나를 나눈다. 내용은 정해지지 않는다.
// 거짓이면 메모리가 모자란 것이고 오류를 이미 알렸다.
//
// 사용 예:
//   Span<uint32> order;
//   Span<bool> marks;
//   if (!SplitScratch(context, count, elementCount, order, marks)) { return; }
template <typename First, typename Second>
bool SplitScratch(RigNodeContext& context, usize firstCount, usize secondCount, Span<First>& first,
                  Span<Second>& second) noexcept {
    static_assert(alignof(First) <= MaxRigValueAlignment && alignof(Second) <= MaxRigValueAlignment,
                  "Rig scratch memory has the alignment of rig values");
    // 정렬의 배수로 맞춰 Second가 제자리에서 시작한다.
    constexpr usize SecondAlign = alignof(Second);
    const usize firstBytes =
        (firstCount * sizeof(First) + SecondAlign - 1) / SecondAlign * SecondAlign;
    const usize bytes = firstBytes + secondCount * sizeof(Second);
    const Span<uint8> memory = context.Scratch<uint8>(bytes);
    if (memory.Size() != bytes) {
        return false;
    }

    void* const start = memory.Data();
    first = Span<First>(static_cast<First*>(start), firstCount);
    second = Span<Second>(static_cast<Second*>(static_cast<void*>(memory.Data() + firstBytes)),
                          secondCount);
    return true;
}

} // namespace rocks::rig_nodes
