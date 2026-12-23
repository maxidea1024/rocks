#pragma once

#include <Core/Memory/SharedPtr.h>
#include <StateTree/StateTreeEvent.h>

namespace rocks {

// 대기열·상태 선택·활성 상태가 나눠 가지는 event다(UE FStateTreeSharedEvent — Docs/Design/StateTree
// 9.2절). 빈 포인터는 event 없음이고, 같은 event인지는 주소로 본다.
using StateTreeSharedEvent = SharedPtr<const StateTreeEvent>;

} // namespace rocks
