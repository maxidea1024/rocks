#pragma once

#include <Core/Result.h>

namespace rocks {

struct PlumePortIssue;
struct PlumePortIssueContext;

// 포트 문제 종류 하나의 고침이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절 — UE FNiagaraDataInterfaceFix). issue는 같은
// context로 모은 문제다. 객체를 고친다(편집기 PU17이 되돌리기 transaction 안에서 부른다). 오류:
// 고칠 대상을 다시 찾지 못함(NotFound — 그 사이 데이터가 바뀜), 빌리기·쓰기 오류.
using PlumePortIssueFixFunction = Result<void> (*)(const PlumePortIssueContext& context,
                                                   const PlumePortIssue& issue) noexcept;

} // namespace rocks
