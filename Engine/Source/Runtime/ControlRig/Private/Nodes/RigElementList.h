#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementFilter.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Span.h>

namespace rocks::rig_nodes {

RigElementFilter ReadFilter(const RigValueView& value) noexcept;

bool PassesFilter(RigElementKind kind, RigElementFilter filter) noexcept;

// 노드가 찾은 요소의 번호를 모았다가 배열 핀에 한꺼번에 쓴다. context의 Scratch를 차지하므로 다 쓸
// 때까지 노드가 Scratch를 부르지 않는다. 요소마다 한 번만 넣는다. 메모리가 모자라면 오류를 이미
// 알렸고, 넣는 것은 버려진다.
class RigElementList {
public:
    explicit RigElementList(RigNodeContext& context) noexcept
        : context_(context), memory_(context.Scratch<uint32>(context.Hierarchy().ElementCount())) {
    }

    void Add(uint32 element) noexcept {
        if (count_ < memory_.Size()) {
            memory_[count_++] = element;
        }
    }

    // element를 따르는 요소를 가까운 것부터 더한다. 모은 것에는 element만 있을 수 있다.
    void AddFollowers(uint32 element, bool isRecursive) noexcept;

    void Reverse() noexcept;

    // element를 뺀다. 나머지의 차례는 그대로다. 없으면 아무 일도 하지 않는다.
    void Remove(uint32 element) noexcept;

    // filter에 맞는 것만 쓴다. 찾은 번호도 함께 적는다.
    void WriteTo(const RigValueSlot& items,
                 RigElementFilter filter = RigElementFilter::All) const noexcept;

private:
    RigNodeContext& context_;
    Span<uint32> memory_;
    uint32 count_ = 0;
};

} // namespace rocks::rig_nodes
