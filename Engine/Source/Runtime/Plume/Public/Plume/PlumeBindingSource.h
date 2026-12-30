#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌더러 binding 이름이 어느 이름공간에서 왔는가다(UE ENiagaraBindingSource —
// Docs/Design/Plume 10.12.3절).
ROCKS_ENUM()
enum class PlumeBindingSource : uint8 {
    // 렌더러 소스 모드의 이름공간이다(Particles 또는 이미터).
    ImplicitFromSource = 0,
    // Particles. 이름공간이다.
    ExplicitParticles = 1,
    // 이미터 이름공간이다.
    ExplicitEmitter = 2,
    // System. 이름공간이다.
    ExplicitSystem = 3,
    // User. 이름공간이다.
    ExplicitUser = 4,
};

} // namespace rocks
