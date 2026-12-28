#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 문서의 노드 하나의 자리다. 접힌 그래프 안의 노드는 그 접힌 그래프로 적는다.
struct ControlRigSourceNode {
    static constexpr uint32 NoCall = NumericLimits<uint32>::Max();

    Guid graph;
    Guid node;
    // 다른 rig의 함수 안이면 그 rig 에셋의 id다. 비어 있으면 컴파일한 rig다.
    Guid asset{};
    // 함수 안이면 ControlRigSourceMap::calls의 번호다. 함수를 두 번 부르면 저마다 다르다.
    uint32 call = NoCall;

    friend constexpr bool operator==(const ControlRigSourceNode&,
                                     const ControlRigSourceNode&) noexcept = default;
};

} // namespace rocks
