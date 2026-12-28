#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <Core/Containers/Span.h>

namespace rocks::rig_nodes {

// SplitScratch가 떼어 줄 배열 하나다.
template <typename T>
struct RigScratchPart {
    Span<T>& out;
    usize count = 0;
};

template <typename T>
RigScratchPart(Span<T>&, usize) -> RigScratchPart<T>;

// 노드가 임시 배열 여럿을 함께 쓸 때 context의 Scratch 하나를 나눈다. 내용은 정해지지 않는다.
// 거짓이면 메모리가 모자란 것이고 오류를 이미 알렸다.
//
// 사용 예:
//   Span<uint32> order;
//   Span<bool> marks;
//   if (!SplitScratch(context, RigScratchPart{order, count},
//                     RigScratchPart{marks, elementCount})) { return; }
template <typename... Ts>
bool SplitScratch(RigNodeContext& context, RigScratchPart<Ts>... parts) noexcept {
    static_assert(((alignof(Ts) <= MaxRigValueAlignment) && ...),
                  "Rig scratch memory has the alignment of rig values");
    usize bytes = 0;
    const auto place = [&bytes](usize count, usize size, usize alignment) noexcept {
        const usize start = (bytes + alignment - 1) / alignment * alignment;
        bytes = start + count * size;
        return start;
    };
    // 중괄호 안은 앞에서부터 셈한다.
    const usize starts[] = {place(parts.count, sizeof(Ts), alignof(Ts))...};
    const Span<uint8> memory = context.Scratch<uint8>(bytes);
    if (memory.Size() != bytes) {
        return false;
    }

    usize index = 0;
    const auto give = [&]<typename T>(RigScratchPart<T>& part) noexcept {
        void* const data = part.count != 0 ? memory.Data() + starts[index] : nullptr;
        part.out = Span<T>(static_cast<T*>(data), part.count);
        ++index;
    };
    (give(parts), ...);
    return true;
}

} // namespace rocks::rig_nodes
