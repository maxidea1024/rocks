#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <PlumeSchema/PlumePortUpgradeResult.h>

namespace rocks {

// PlumeUpgradePortCalls가 포트 함수 호출 노드마다 내는 결과 한 줄이다(9.7.4절). graph·node는 문서
// 안 id, fromVersion은 갱신 전 노드 판, toVersion은 서술 판이다.
struct PlumePortUpgradeEntry {
    Guid graph;
    Guid node;
    PlumePortUpgradeResult result = PlumePortUpgradeResult::AlreadyCurrent;
    uint32 fromVersion = 0;
    uint32 toVersion = 0;
};

} // namespace rocks
