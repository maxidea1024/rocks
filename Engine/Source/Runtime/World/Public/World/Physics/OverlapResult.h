#pragma once

#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 장면 overlap 질의 결과 하나다(Docs/Design/PhysicsModule 4.5절·7.1.9절 — UE FOverlapResult). 겹친
// 컴포넌트 하나에 결과 하나다(같은 컴포넌트의 여러 형상·body는 합친다). 겹친 articulated body의
// 컴포넌트가 multiBodyOverlap이면 (컴포넌트, body 번호)마다 하나다(UE bMultiBodyOverlap — 9.4절).
struct OverlapResult {
    // 겹친 컴포넌트와 그 소유 Actor다.
    ObjectHandle component;
    ObjectHandle actor;
    // 겹친 body 번호다(multiBodyOverlap인 컴포넌트의 articulated body일 때만 — 아니면 NoBodyIndex).
    int32 item = NoBodyIndex;
    // 막는 겹침인지다(질의 필터의 막음 — 4.4절).
    bool blockingHit = false;
};

} // namespace rocks
