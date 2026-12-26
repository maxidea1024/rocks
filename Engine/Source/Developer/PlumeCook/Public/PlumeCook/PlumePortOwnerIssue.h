#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Plume/PlumePortOwnerKind.h>
#include <PlumeSchema/PlumePortDefaultIssue.h>

namespace rocks {

// 그래프 주인 하나의 portDefaults 진단 한 줄이다(Docs/Design/Plume/09-DataPorts/
// 09.9-Pu8cPortCook.ko.md 9.9.6절 — PlumeMakePortObjects가 주인마다 PlumeCheckPortDefaults를 불러
// 모은다).
// - owner: System·Emitter·Script다.
// - emitter: owner Emitter면 slot 번호, 아니면 -1이다.
// - script·scriptVersion: owner Script면 스크립트 id와 판, 아니면 빈 값이다.
// - issue: 표 안 원소 번호·노드 id·진단 종류다.
// - used: 어떤 Object 근원의 origin 원소가 이 주인의 이 노드다(실행이 쓰는 원소 — 쿠킹 Error).
//   거짓이면 쓰지 않는 원소다(시스템·이미터는 경고, 스크립트는 없음).
struct PlumePortOwnerIssue {
    PlumePortOwnerKind owner = PlumePortOwnerKind::None;
    int32 emitter = -1;
    AssetId script;
    Guid scriptVersion;
    PlumePortDefaultIssue issue;
    bool used = false;
};

} // namespace rocks
