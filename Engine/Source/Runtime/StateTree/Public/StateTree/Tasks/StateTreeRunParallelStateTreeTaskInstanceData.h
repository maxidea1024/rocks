#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

class StateTreeParallelRun;

// StateTreeRunParallelStateTreeTask의 매개변수와 실행이다.
ROCKS_STRUCT()
struct StateTreeRunParallelStateTreeTaskInstanceData {
    ROCKS_GENERATED_BODY()

    // 나란히 돌릴 tree의 전역 매개변수 가운데 바꾼 것이다. 컴파일이
    // StateTreeRunParallelStateTreeTask::stateTree에서 만든다.
    ROCKS_PROPERTY() PropertyBag parameters;

    // 도는 tree다(들어가기와 나가기 사이에만 있다).
    ROCKS_NATIVE() SharedPtr<StateTreeParallelRun> run;
};

} // namespace rocks
