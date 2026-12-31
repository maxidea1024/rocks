#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>

namespace rocks {

// static bool 머티리얼 교체 하나다(PlumeStaticSwitchCook). renderer는 Sprite·Ribbon 렌더러이고,
// material은 교환 전에는 쿠킹 값(파생 instance), 교환 뒤에는 편집 값(원래 머티리얼)을 쥔다.
// bindings도 같다 — 교환 전에는 쿠킹 값(빈 목록), 교환 뒤에는 편집 값(렌더러의 static bool
// binding). exchanged는 지금 렌더러가 쿠킹 값을 쥐었는가다(되돌리기가 실패한 job만 다시 되돌린다).
//
// 수명: PlumeStaticSwitchCook이 가진다. 이동만 된다.
struct PlumeStaticSwitchCookJob {
    explicit PlumeStaticSwitchCookJob(Allocator& allocator) noexcept : bindings(allocator) {
    }

    ObjectHandle renderer{};
    ObjectHandle material{};
    Array<PlumeMaterialStaticBoolParameter> bindings;
    bool exchanged = false;
};

} // namespace rocks
