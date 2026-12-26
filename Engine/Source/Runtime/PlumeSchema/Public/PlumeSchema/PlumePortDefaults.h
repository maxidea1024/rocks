#pragma once

#include <Base/Compiler.h>

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <PlumeSchema/PlumePortDefaultIssue.h>

namespace rocks {

class ObjectRegistry;

// 그래프 주인(PlumeScriptVersion·PlumeEmitterVersion·PlumeSystem)의 portDefaults를 그 그래프와
// 맞춰 본다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절, 09.9-Pu8cPortCook
// 9.9.5절). 문제마다 원소 차례로 out에 한 줄을 더한다(원소 하나에 문제 하나 — 표의 첫 문제).
// 노드 찾기는 문서 전체(하위 그래프 포함)다. 쿠킹(PlumeMakePortObjects)이 같은 함수를 부르고
// 진단을 쿠킹 경고·오류로 옮긴다.
// 사용 예:
//   Array<PlumePortDefaultIssue> issues(allocator);
//   if (auto checked = PlumeCheckPortDefaults(version.graph, version.portDefaults, objects,
//                                             access, versionHandle, issues);
//       !checked) { ... }
// 인자: registry — port 객체 class·Outer를 읽고(소유 스레드) document Name을 그 NamePool로 푼다.
// access — 그 읽기의 접근 문맥이다(쿠킹·편집기 실행이 자기 문맥을 넘긴다).
// owner — defaults를 가진 그래프 주인 handle이다. 그 아래 holder(PlumePortDefaultHolderName)가
// 없거나, 살아 있지 않거나, class가 PlumePortDefaultObjects가 아니면 살아 있는 port는 모두
// OutsideHolder다.
// 오류: registry에 NamePool이 없으면 Unsupported, owner가 null이면 InvalidArgument, owner handle
// 오류(StaleHandle 등 — holder 찾기), Input 노드 속성 읽기 오류(InvalidArgument 등),
// OutOfMemory(진단 목록 — out은 그때까지의 줄).
ROCKS_PLUMESCHEMA_API Result<void>
PlumeCheckPortDefaults(const nodegraph::GraphDocument& document,
                       const StructRefArray<PlumeGraphPortDefault>& defaults,
                       ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle owner, Array<PlumePortDefaultIssue>& out) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// owner(그래프 주인) 아래 holder(PlumePortDefaultObjects, 이름 PlumePortDefaultHolderName — 없으면
// 만든다)에 node의 기본값 객체를 만든다(09.9-Pu8cPortCook 9.9.5절). 객체는 portClass의 새 객체이고
// 이름은 "Port_" + node Guid 32자리 hex 소문자(high 다음 low)라 결정적이며 노드마다 하나다. 표
// 원소(PlumeGraphPortDefault{node, port})는 호출자가 더한다.
// 사용 예:
//   auto port = PlumeNewPortDefault(registry, access, systemHandle, inputNode.id, curveClass);
//   if (!port) { return Result<void>::Failure(port.Error()); }
//   // system.portDefaults에 {inputNode.id, port.Value().Handle()} 원소를 더한다
// 오류: portClass가 등록된 포트 class가 아님 InvalidArgument, owner가 그래프 주인이 아님
// TypeMismatch, holder 이름에 다른 class 객체나 파괴 요청 뒤 객체가 있음·그 노드 이름의 객체가
// 이미 있음 AlreadyExists, owner handle·NewObject 오류. 포트 객체 생성이 실패해도 새로 만든
// holder는 남는다 (빈 holder — 다음 호출이 다시 쓴다). 수명: 돌려준 RootRef를 놓아도 객체는 holder
// 아래 하위 객체로 남는다(패키지 정책). 스레드: registry 소유 스레드다.
ROCKS_PLUMESCHEMA_API Result<RootRef<PlumeDataPort>>
PlumeNewPortDefault(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle owner,
                    Guid node, TypeId portClass) noexcept;
#endif

} // namespace rocks
