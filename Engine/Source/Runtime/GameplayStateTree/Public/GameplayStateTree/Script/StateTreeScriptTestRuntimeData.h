#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>

namespace rocks {

class StateTreeScriptInstance;

// 스크립트 condition과 consideration의 객체다. 처음 평가할 때 만들고 tree가 멈추면 없어진다
// (Docs/Design/StateTree 13.5절).
ROCKS_STRUCT()
struct StateTreeScriptTestRuntimeData {
    ROCKS_GENERATED_BODY()

    ROCKS_NATIVE() SharedPtr<StateTreeScriptInstance> object;
    // 객체를 만들지 못했는지와 그때 클래스의 revision이다(등록되지 않았으면 0). 클래스가 그대로면
    // 다시 만들어 보지 않는다.
    ROCKS_NATIVE() bool failed = false;
    ROCKS_NATIVE() uint32 failedRevision = 0;
};

} // namespace rocks
