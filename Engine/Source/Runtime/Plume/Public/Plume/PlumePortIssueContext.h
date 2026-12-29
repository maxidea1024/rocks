#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;
struct PlumeCompiledSystemData;

// PlumePortIssueContext::source의 "근원 없음" 값이다(쓰지 않는 포트·컴파일 전 — 포트 객체만으로
// 보는 항목만 판정한다).
inline constexpr uint32 PlumePortIssueNoSource = NumericLimits<uint32>::Max();

// 포트 문제 수집·고침의 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절). 판정 단위는 컴파일 결과의 포트 근원이다(같은
// 모듈 원본의 기본 포트를 두 이미터가 쓰면 근원이 둘이고 Self가 다르게 풀린다 — PUD413). 부르는
// 쪽(스택 편집기 PU17)이 근원 번호와 그 근원의 포트 객체를 함께 준다.
// - registry·access: 포트·시스템·이미터 판을 빌리는 곳이다(고침은 쓰기 접근).
// - port: 포트 객체다(null이면 InvalidArgument).
// - system: 포트가 든 시스템이다(null 가능 — 이미터 편집기, UE Asset == nullptr).
// - compiled: 그 시스템의 컴파일 결과다(null 가능). 부르는 쪽이 시스템에서 풀어 준다.
// - source: compiled->portSources 번호다. 없으면 PlumePortIssueNoSource다.
//
// 사용 예(스택 편집기 — 근원 3의 포트 객체):
//   PlumePortIssueContext context{.registry = registry, .access = access, .port = port,
//                                 .system = system, .compiled = &compiled, .source = 3};
//   Array<PlumePortIssue> issues(allocator);
//   if (auto collected = PlumeCollectPortIssues(context, issues); !collected) { ... }
//
// 수명: 부르는 동안 모든 참조가 살아 있어야 한다.
struct PlumePortIssueContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle port;
    ObjectHandle system;
    const PlumeCompiledSystemData* compiled = nullptr;
    uint32 source = PlumePortIssueNoSource;
};

} // namespace rocks
