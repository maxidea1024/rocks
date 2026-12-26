#pragma once

#include <StateTree/Debugger/StateTreeDebugEvent.h>

namespace rocks {

// 도는 StateTree의 사건을 받는 쪽이다(UE UE::StateTree::Debug의 delegate — Docs/Design/StateTree
// 14.2절). StateTreeInstanceData::SetDebugObserver로 건다. Release 빌드에서는 불리지 않는다.
//
// 사용 예:
//   class EnterLog final : public StateTreeDebugObserver {
//       void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override { ... }
//   };
//   EnterLog log;
//   data.SetDebugObserver(&log);   // data보다 오래 살아야 한다. 없애려면 nullptr
class ROCKS_STATETREE_API StateTreeDebugObserver {
public:
    virtual ~StateTreeDebugObserver() noexcept = default;

    // tree를 돌리는 스레드에서, 실행기 안에서 불린다. 읽기만 한다: 이 안에서 그 tree를 시작하거나
    // 멈추거나 tick하지 않고, event를 보내지 않으며, 관찰자를 바꾸지 않는다.
    virtual void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept = 0;
};

} // namespace rocks
