#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 포트 편집기 문제 하나다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.2절 — PlumeCollectPortIssues가 채운다). 정도·글·고침은 (portType, kind)의 종류 서술
// (PlumePortRegistry::FindIssueKind)이 가진다.
// - portType: 문제를 낸 포트의 Plume 타입이다(PlumeCollectPortIssues가 채운다 — 수집 함수는 두지
//   않아도 된다).
// - kind: 그 포트 class 안의 종류 번호다(포트의 kind enum 값).
// - detail: 종류 본문 글의 {0} 값 하나다. 뜻과 모양은 종류마다 정한다(예 SkeletalMesh 영역 목록은
//   ", "로 이은 이름). 쓰는 쪽은 나누지 않고 그대로 넣는다. 인자가 없는 종류는 빈 글이다.
struct PlumePortIssue {
    explicit PlumePortIssue(Allocator& allocator) noexcept : detail(allocator) {
    }

    PlumeTypeId portType;
    uint32 kind = 0;
    String detail;
};

} // namespace rocks
