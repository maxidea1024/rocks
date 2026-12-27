#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeRendererInfoIssue.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 렌더러 정보 포트 port의 편집기 문제를 out에 하나 더한다(없으면 더하지 않는다 — Docs/Design/Plume/
// 09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md 9.14.7절, UE GetFeedback, PUD302). 차례는
// PlumeRendererInfoIssueKind 값 차례이고 첫 해당 하나만이다(UE else if). system은 null일 수
// 있다(이미터 편집기 — RendererOutsideSystem을 보지 않는다). 렌더러 Outer는 그 렌더러를 가진 이미터
// 판이다 (9.14.6절 규칙 — 고아 판정이 기댄다).
//
// 사용 예(스택 편집기 문제 목록):
//   Array<PlumeRendererInfoIssue> issues(allocator);
//   if (auto checked = PlumeRendererInfoIssues(registry, access, port, system, issues); !checked) {
//       return checked;
//   }
//
// 오류: port null InvalidArgument, port class가 렌더러 정보 포트가 아님·system이 PlumeSystem이 아님
// TypeMismatch, 빌리기 오류(참조 대상의 NotFound·StaleHandle·Destroyed는 BrokenReference 문제),
// 할당 실패.
// 스레드: registry 소유 스레드다.
ROCKS_PLUME_API Result<void> PlumeRendererInfoIssues(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle port, ObjectHandle system,
                                                     Array<PlumeRendererInfoIssue>& out) noexcept;

} // namespace rocks
