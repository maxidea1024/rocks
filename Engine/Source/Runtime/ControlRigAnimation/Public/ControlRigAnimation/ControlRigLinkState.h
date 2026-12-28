#pragma once

#include <Base/Types.h>

namespace rocks {

// 잇기 한 줄이 쓰이는지, 쓰이지 않으면 까닭이다(Docs/Design/ControlRig 12.2절). 돌 때마다 다시
// 정하므로 까닭이 없어지면 이어진다.
enum class ControlRigLinkState : uint8 {
    Linked,
    // rig를 아직 쓸 수 없어서 보지 않았다.
    NotReady,
    // 다른 Actor를 쓰는데 그 Actor가 아직 없다.
    WaitingForActor,
    MissingComponent,
    MissingInstance,
    MissingElement,
    // 자리가 없는 요소다: 커브와 채널.
    WrongElementKind,
    // 뒤의 줄이 같은 요소에 쓰거나 같은 대상을 움직인다.
    Replaced,
    // 이 컴포넌트 자신이다.
    OwnComponent,
    // 이 컴포넌트가 대상에(대상의 자손에) 붙어 있어, 대상을 움직이면 rig도 움직인다.
    CarriesTheRig,
    // 시작한 뒤에 움직일 수 없는 컴포넌트다(Static, Stationary).
    NotMovable,
    // 물리가 움직인다.
    Simulating,
    // 서버가 움직인다.
    MovedByServer,
    // 자리를 셈할 수 없다: 값이 유한하지 않거나, 붙은 곳의 크기가 0이다. 쓸 수 있는 값이 나오면
    // 그때부터 쓴다.
    UnusableTransform
};

} // namespace rocks
