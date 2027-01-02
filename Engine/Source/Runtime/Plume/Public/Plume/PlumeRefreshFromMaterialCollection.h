#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumeMaterialLinkIssue.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class PlumeParameterCollection;
struct FlattenedParameterCollection;

// 매개변수 컬렉션을 머티리얼 파라미터 컬렉션에 맞춰 새로 고친다(Docs/Design/Plume/
// 12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md 12.13.3절 — UE
// UNiagaraParameterCollection::RefreshSourceMaterialCollection). 편집기(PU23)와 시험이 쓴다.
//
// material(sourceMaterialCollection을 FlattenParameterCollection으로 펼친 것 — base 포함)의 이름
// X마다 "NPC.<ns>.X"를 찾는다. scalar는 Float, vector는 Color 매개변수다. 없으면 끝에 더하고,
// 있으면 값을 펼친 기본값(base override를 입힌 값 — PUD563)으로 맞춘다. 같은 이름이 다른 타입으로
// 있으면 그 이름만 건너뛰고 issues에 TypeMismatch로 적는다(PUD562). 머티리얼에 같은 이름이 scalar·
// vector 둘 다면 scalar만 맞추고 BothKinds를 적는다. 이어지지 않은 매개변수와 머티리얼에서 사라진
// 이름은 그대로다(UE도 지우지 않는다).
//
// 사용 예:
//   FlattenedParameterCollection flat(allocator);
//   (void)FlattenParameterCollection(registry, access,
//   collection.sourceMaterialCollection.Handle(),
//                                    flat);
//   Array<PlumeMaterialLinkIssue> skipped(allocator);
//   if (auto done = PlumeRefreshFromMaterialCollection(collection, flat, names, skipped); !done) {}
//
// names는 collection과 material을 읽은 Registry의 pool이다. 오류: namespace가 비면
// InvalidArgument(바꾸지 않음), 이름 읽기·만들기 실패(그 pool의 오류), OutOfMemory. 실패하면
// 컬렉션이 일부 바뀌어 있을 수 있다(편집기는 트랜잭션 안에서 부른다).
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_PLUME_API Result<void>
PlumeRefreshFromMaterialCollection(PlumeParameterCollection& collection,
                                   const FlattenedParameterCollection& material, NamePool& names,
                                   Array<PlumeMaterialLinkIssue>& issues) noexcept;

} // namespace rocks

#endif
