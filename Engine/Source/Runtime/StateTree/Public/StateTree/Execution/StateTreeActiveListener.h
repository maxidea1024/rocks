#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <StateTree/StateTreeDelegateListener.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeExecutionContext;

// dispatcher가 알릴 때 부르는 콜백이다(UE FSimpleDelegate — 인자는 SRD69). 받은 문맥에서 "지금
// 노드"는 콜백을 묶은 노드다. 문맥은 콜백이 끝날 때까지만 쓴다.
//
// 알리는 쪽이 갱신 밖이면(약한 문맥의 BroadcastDelegate·FinishTask) 콜백도 갱신 밖에서 불린다.
// 그때 문맥 data는 비어 있고 외부 data는 읽을 수 없다. 외부 data를 읽는 콜백은
// IsExternalDataReady()를 먼저 묻는다.
using StateTreeDelegateCallback = Delegate<void(StateTreeExecutionContext&)>;

// 묶인 콜백 하나다(UE FStateTreeDelegateActiveListeners::FActiveListener — Docs/Design/StateTree
// 9.12절).
struct StateTreeActiveListener {
    StateTreeDelegateListener listener;
    StateTreeDelegateCallback callback;
    // 묶은 노드의 실행 tree id다. listener·dispatcher·노드 번호는 그 안의 번호다.
    uint32 tree = 0;
    // 묶은 노드가 속한 활성 상태의 id다(전역 노드는 0).
    uint32 stateId = 0;
    // 묶은 노드 번호다.
    StateTreeIndex16 node;
    // 알리는 동안 풀렸다. 가장 바깥 알리기가 끝나면 지운다.
    bool removed = false;
};

} // namespace rocks
