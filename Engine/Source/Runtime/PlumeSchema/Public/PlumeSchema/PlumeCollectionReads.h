#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

// 그래프가 읽을 수 있는 매개변수 컬렉션 namespace를 모으는 공용 규칙이다(Docs/Design/Plume/
// 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.8절). 시스템 컴파일
// 키(PlumeCompiler)와 저장 태그 hook(PlumeSchema)이 같은 함수를 불러 둘이 어긋나지 않는다. 모으기는
// 넓다(죽은 가지·주석 안 글·대소문자가 틀린 npc.도 모은다) — 넓어도 틀리지 않고, 좁으면 키·쿠킹
// 의존이 낡는다.
//
// 사용 예:
//   Array<String> spaces(allocator);
//   if (auto collected = CollectPlumeCollectionReads(document, allocator, spaces); !collected)
//   {...} SortPlumeCollectionReads(spaces);   // byte 순, 겹침 없음
//
// 스레드: 문서를 읽기만 한다.
namespace rocks {

// text가 "NPC.<namespace>.…" 꼴이면(첫 마디는 ASCII 대소문자 무시, namespace는 비지 않고 뒤에
// '.'가 있음) namespace를 ASCII 소문자로 out에 더한다(이미 있으면 더하지 않는다). 꼴이 아니면 아무
// 일도 없다. 오류: 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void> AddPlumeCollectionRead(StringView text, Allocator& allocator,
                                                          Array<String>& out) noexcept;

// namespace 하나를 ASCII 소문자로 out에 더한다(이미 있으면 더하지 않는다). 컬렉션 태그 hook과 쿠킹
// 찾기가 컬렉션 쪽 namespace를 같은 규칙으로 맞출 때 쓴다. 오류: 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void> AddPlumeCollectionSpace(StringView space, Allocator& allocator,
                                                           Array<String>& out) noexcept;

// document의 노드 속성에서 모은다: 핀 목록 노드(PlumePinListProperties)와 코드 노드의 입력·출력 핀
// 이름, 입력 노드 이름, 코드 노드 원문 안의 "NPC.<namespace>." 낱말. out을 비우지 않는다.
// 오류: 속성 Record 손상(그 Record의 오류), 할당 실패.
ROCKS_PLUMESCHEMA_API Result<void>
CollectPlumeCollectionReads(const nodegraph::GraphDocument& document, Allocator& allocator,
                            Array<String>& out) noexcept;

// out을 byte 순으로 정렬한다(AddPlumeCollectionRead가 겹침을 이미 막는다).
ROCKS_PLUMESCHEMA_API void SortPlumeCollectionReads(Array<String>& out) noexcept;

} // namespace rocks
