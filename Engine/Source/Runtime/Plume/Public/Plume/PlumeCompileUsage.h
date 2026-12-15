#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴파일 상수 Script.Usage 값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 컴파일 상수, UE ENiagaraCompileUsageStaticSwitch와 같은 값). 모듈은
// static 분기로 지금 단계가 생성·갱신 어느 쪽인지 고른다.
enum class PlumeCompileUsage : int32 {
    Spawn = 0,
    Update = 1,
    Event = 2,
    SimulationStage = 3,
    Default = 4,
};

} // namespace rocks
