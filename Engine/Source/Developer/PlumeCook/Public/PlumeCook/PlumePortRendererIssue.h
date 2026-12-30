#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 정보 포트 사본이 이 시스템 밖 렌더러를 가리킨다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.6절 — PlumeMakePortObjects가 채우고 쿠킹이 Error
// PlumePortRendererOutsideSystem으로 올린다, PUD305).
// - source: 그 사본의 근원 번호(compiled.portSources 차례)다.
struct PlumePortRendererIssue {
    uint32 source = 0;
};

} // namespace rocks
