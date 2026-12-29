#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeSchema/PlumePortCallPins.h>
#include <PlumeSchema/PlumePortUpgradeEntry.h>

namespace rocks {

class ObjectRegistry;

// 포트 함수 호출 노드(Plume.Call — portType·function)의 핀과 판 올림이다
// (Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절).

// 포트 함수 호출 노드의 핀 목록과 입력 기본값을 서술(PlumePortRegistry)에서 만든다(UE
// UNiagaraNodeFunctionCall::AllocateDefaultPins의 DI 함수 꼴). 핀 이름·타입 Name은
// registry.Names()에 intern하고, 기본값은 PlumePinValue Record(매개변수 저장소 값 형식)로 쓴다.
// 사용 예(새 호출 노드):
//   PlumePortCallPins pins(allocator);
//   if (auto made = PlumeMakePortCallPins(portType, "Scale", objects, pins); !made) { ... }
//   properties.inputs = Move(pins.inputs);
// 오류(오류면 out 셋을 비운다): registry에 NamePool이 없으면 Unsupported, portType이 포트 타입이
// 아니면 InvalidArgument, 함수가 없으면 NotFound(대소문자 구별), intern·Record 쓰기 오류
// (OutOfMemory 등). 스레드: registry 소유 스레드.
ROCKS_PLUMESCHEMA_API Result<void> PlumeMakePortCallPins(PlumeTypeId portType, StringView function,
                                                         ObjectRegistry& registry,
                                                         PlumePortCallPins& out) noexcept;

// 문서 안 포트 함수 호출 노드를 모두 서술 판으로 올린다(헤드리스 — 편집기가 그래프를 열 때
// GraphMutator Reload 전, 쿠킹이 컴파일 전에 부른다, UE 로드 갱신). 노드마다 결과 한 줄을 out에
// 쓴다(PlumePortUpgradeResult). 올리는 노드는 서술 upgrade를 부르고, 핀 목록·판·specifier를 다시
// 쓰고, 간선·입력값의 핀 key를 renames대로 바꾸고, 사라진 핀의 간선·값은 retainedPins로 남긴 뒤
// 문서를 정규화한다. 포트 타입·함수를 찾지 못한 노드는 건너뛴다(컴파일 오류 — PU8b).
// 사용 예:
//   Array<PlumePortUpgradeEntry> results(allocator);
//   if (auto upgraded = PlumeUpgradePortCalls(version.graph, objects, scratch, results); !upgraded)
//   {
//       ...
//   }
// 인자: document — 그 배열 allocator로 사본을 만들고 성공하면 사본으로 바꾼다. scratch — 임시 할당.
// 오류(문서는 그대로, out은 빈다): registry에 NamePool이 없으면 Unsupported, 노드 속성 읽기 오류
// (InvalidArgument 등), upgrade 오류, OutOfMemory. 스레드: registry 소유 스레드·문서 소유 lane.
ROCKS_PLUMESCHEMA_API Result<void>
PlumeUpgradePortCalls(nodegraph::GraphDocument& document, ObjectRegistry& registry,
                      Allocator& scratch, Array<PlumePortUpgradeEntry>& out) noexcept;

// source를 고치지 않고 판 올림 사본을 만든다(쿠킹·컴파일 입력 — 자산 객체는 빌린 채 그대로다,
// 9.7.4절 PUD405). 올린 노드가 있으면 참이고 out을 올린 사본으로 바꾼다(out 배열 allocator로
// 만든다). 올릴 노드가 없으면 거짓이고 out은 그대로다. entries는 PlumeUpgradePortCalls의 out과
// 같다(NoUpgrade·Newer 노드는 사본에서도 그대로라 컴파일이 Error로 알린다).
// 사용 예:
//   nodegraph::GraphDocument upgraded(allocator);
//   auto made = PlumeUpgradePortCallsCopy(version.graph, objects, scratch, upgraded, entries);
//   if (!made) { ... }
//   const nodegraph::GraphDocument& compiled = made.Value() ? upgraded : version.graph;
// 오류(out은 그대로, entries는 빈다): PlumeUpgradePortCalls와 같다.
// 스레드: registry 소유 스레드.
ROCKS_PLUMESCHEMA_API Result<bool>
PlumeUpgradePortCallsCopy(const nodegraph::GraphDocument& source, ObjectRegistry& registry,
                          Allocator& scratch, nodegraph::GraphDocument& out,
                          Array<PlumePortUpgradeEntry>& entries) noexcept;

} // namespace rocks
