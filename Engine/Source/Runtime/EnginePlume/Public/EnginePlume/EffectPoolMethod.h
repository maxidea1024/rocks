#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 생성 함수의 컴포넌트 풀 방식이다(Docs/Design/Plume/08-Simulation/
// 08.24-Pu5h4SpawnFunctions.ko.md 8.24.1절 — UE ENCPoolMethod의 사용자 값). 풀은 PU12에서 다시
// 본다(PUO23 — PUD165).
// - None: 풀을 쓰지 않는다.
// - AutoRelease: 완료 뒤 컴포넌트가 풀로 돌아간다. 쓰는 쪽이 보는 동작이 None과 같아 지금은
//   None으로 돌고 경고를 프로세스에 한 번 낸다.
// - ManualRelease: 쓰는 쪽이 놓을 때까지 컴포넌트가 남는다. 지금은 Unsupported다.
ROCKS_ENUM(ScriptType)
enum class EffectPoolMethod : uint8 {
    None = 0,
    AutoRelease = 1,
    ManualRelease = 2,
};

} // namespace rocks
