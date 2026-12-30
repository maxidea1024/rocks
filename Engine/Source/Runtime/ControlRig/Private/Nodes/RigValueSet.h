#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigNodeContext.h>
#include <Core/Containers/Span.h>

namespace rocks::rig_nodes {

// 배열의 원소를 값으로 찾는 표다. 원소의 번호를 담는다. 같은지는 AreRigValuesEqual이고 해시는 찾는
// 데만 쓰므로, 해시가 겹쳐도 다른 값을 같다고 하지 않는다. NaN이 든 값은 무엇과도 같지 않아 담지
// 않는다.
class RigValueSet {
public:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // 원소 count개를 담는 데 드는 자리의 수다.
    static uint32 SlotCount(uint32 count) noexcept;

    // slots의 크기는 SlotCount(values.Count())다. 셋 모두 표보다 오래 산다. context로는 요소의
    // 이름을 푼다.
    RigValueSet(const RigNodeContext& context, const RigArray& values, Span<uint32> slots) noexcept;

    // 담긴 원소 가운데 value와 같은 것의 번호다. 없으면 None이다. value는 values의 타입이다.
    uint32 Find(const void* value) const noexcept;

    // index번 원소와 같은 것이 이미 있으면 그 번호다. 없으면 담고 None이다.
    uint32 FindOrAdd(uint32 index) noexcept;

    // values의 원소를 모두 담는다. 같은 값은 앞의 것만 남는다.
    void AddAll() noexcept;

private:
    // 같은 값의 자리이거나 담을 빈자리다.
    uint32 FindSlot(const void* value, uint64 hash) const noexcept;

    const RigNodeContext& context_;
    const RigArray& values_;
    Span<uint32> slots_;
};

} // namespace rocks::rig_nodes
