#pragma once

#include <Base/Types.h>

namespace rocks {

// static bool binding 풀이 결과의 종류다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.4.3절 — PlumeResolveStaticBool).
enum class PlumeStaticBoolStatus : uint8 {
    // 값이 정해졌다(PlumeStaticBoolResolution::value).
    Resolved,
    // 시스템 생성·갱신 스크립트가 그 이름에 static 값을 쓰지 않았다.
    NotWritten,
    // 시스템 생성·갱신 스크립트가 다른 값을 썼다(scriptsDiffer — UE는 충돌을 보지 않는다, PUD446).
    Conflict,
    // 쓴 값의 타입이 bool이 아니다(UE는 static bool 타입만 비교한다).
    NotBool,
    // System.·이미터 이름공간이 아니다(Particles.·User. 등 — UE도 입자 속성으로 풀지 않는다).
    UnsupportedNamespace
};

} // namespace rocks
