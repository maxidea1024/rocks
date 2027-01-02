#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumeCollectionMaterialLink.h>
#include <Plume/PlumeMaterialLinkIssue.h>

namespace rocks {

struct FlattenedParameterCollection;

// 레이아웃과 펼친 머티리얼 파라미터 컬렉션(FlattenParameterCollection — base 포함)의 연결 표를
// 만든다(Docs/Design/Plume/12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md
// 12.13.4절). 쿠킹 검사와 런타임이 이 함수 하나를 쓴다.
//
// 규칙: 머티리얼 이름 X(같은 이름·종류가 둘이면 levels가 큰 쪽 — 자기 것 먼저)마다 레이아웃에서
// X를 찾는다(Find — "NPC.<ns>.X", ASCII 대소문자 무시). 항목 타입이 scalar ↔ Float, vector ↔
// Color로 맞으면 연결이다. 같은 이름이 scalar·vector 둘 다면 항목 타입에 맞는 쪽 하나가 이어지고
// BothKinds가 남는다. 맞는 쪽이 없으면 TypeMismatch, 항목이 없으면 Missing이다. links는 항목
// 순서이고 issues(null이면 적지 않음)는 머티리얼 이름 순서(깊은 base부터)다.
//
// 사용 예:
//   Array<PlumeCollectionMaterialLink> links(allocator);
//   Array<PlumeMaterialLinkIssue> issues(allocator);
//   if (auto linked = PlumeLinkMaterialCollection(*layout, flat, names, links, &issues); !linked)
//   {}
//
// names는 머티리얼 이름을 읽은 pool이다(flat.names의 pool). 오류: 이름 읽기 실패(그 pool의
// 오류), OutOfMemory. 실패하면 links·issues 내용은 정해지지 않는다.
// 스레드: 인자를 만든 스레드에서 부른다.
ROCKS_PLUME_API Result<void>
PlumeLinkMaterialCollection(const PlumeCollectionLayout& layout,
                            const FlattenedParameterCollection& material, NamePool& names,
                            Array<PlumeCollectionMaterialLink>& links,
                            Array<PlumeMaterialLinkIssue>* issues) noexcept;

} // namespace rocks
