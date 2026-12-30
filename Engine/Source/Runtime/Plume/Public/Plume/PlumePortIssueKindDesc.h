#pragma once

#include <Base/Types.h>
#include <Plume/PlumePortIssueFixFunction.h>
#include <Plume/PlumePortIssueSeverity.h>
#include <Plume/PlumePortText.h>

namespace rocks {

// 포트 문제 종류 하나의 서술이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절 — PUD413). 정도·글·고침은 종류마다 고정이다(조건에
// 따라 글이 다르면 종류를 나눈다).
// - kind: 포트 class 안의 종류 번호(그 포트의 kind enum 값)다. 한 테이블 안에서 겹치지 않는다.
// - summary·message: 요약·본문 글(UE 글 둘 — 원문은 영어 UE 글, Rocks 추가 종류는 새 글)이다.
//   본문은 {0} 자리에 PlumePortIssue::detail을 넣는다. 키는 비지 않는다.
// - fix: 고침이다(null이면 없음).
// 수명: 서술 테이블과 같다(정적 저장소).
struct PlumePortIssueKindDesc {
    uint32 kind = 0;
    PlumePortIssueSeverity severity = PlumePortIssueSeverity::Warning;
    PlumePortText summary;
    PlumePortText message;
    PlumePortIssueFixFunction fix = nullptr;
};

} // namespace rocks
