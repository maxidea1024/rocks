#include "RigArrayOperation.h"

#include <ControlRig/RigValueTraits.h>
#include <Core/Assert.h>
#include <Core/Math/Transform.h>
#include <Platform/Memory.h>

namespace rocks::rig_nodes {

namespace {

// 이만큼 옮길 때마다 명령 하나로 센다(7.6절).
constexpr uint64 BytesPerInstruction = 64;

// 값 하나의 크기의 상한이다.
constexpr uint32 MaxValueBytes = sizeof(Transform3d);

} // namespace

bool SpendItems(RigNodeContext& context, RigValueType type, uint64 count) noexcept {
    return context.Spend(count * RigValueLayoutOf(type).size / BytesPerInstruction);
}

bool ResolveIndex(RigNodeContext& context, int32 index, uint32 count, uint32& out) noexcept {
    const int64 resolved = index < 0 ? static_cast<int64>(index) + count : index;
    if (resolved < 0 || resolved >= static_cast<int64>(count)) {
        context.Fail(RigNodeError::IndexOutOfRange);
        return false;
    }

    out = static_cast<uint32>(resolved);
    return true;
}

void MoveItems(RigValueType type, void* target, const void* source, uint32 count) noexcept {
    platform::MemoryMove(target, source, static_cast<usize>(count) * RigValueLayoutOf(type).size);
}

void MoveItems(const RigValueSlot& target, uint32 targetFirst, const RigArray& source, uint32 first,
               uint32 count) noexcept {
    if (count != 0) {
        MoveItems(source.Type(), target.Item(targetFirst), source.At(first), count);
    }
}

void ReverseItems(const RigValueSlot& target, const RigArray& source) noexcept {
    const uint32 count = source.Count();
    const uint32 size = RigValueLayoutOf(source.Type()).size;
    ROCKS_ASSERT(size <= MaxValueBytes);
    for (uint32 front = 0; front < (count + 1) / 2; ++front) {
        // 같은 배열이면 한쪽을 쓰기 전에 두 원소를 모두 읽어야 한다.
        alignas(MaxRigValueAlignment) uint8 first[MaxValueBytes];
        const uint32 back = count - 1 - front;
        platform::MemoryCopy(first, source.At(front), size);
        platform::MemoryMove(target.Item(front), source.At(back), size);
        platform::MemoryCopy(target.Item(back), first, size);
    }
}

} // namespace rocks::rig_nodes
