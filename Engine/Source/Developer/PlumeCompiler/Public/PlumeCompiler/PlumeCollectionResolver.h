#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeResolvedCollection.h>

// 시스템 컴파일이 "NPC.<namespace>." 읽기의 매개변수 컬렉션을 찾는 interface다(Docs/Design/Plume/
// 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.4절, UE
// FNiagaraEditorModule::FindCollectionForVariable). 쿠킹은 자산 색인으로, 시험은 문서 표로
// 구현한다.
//
// 사용 예:
//   class Collections final : public PlumeCollectionResolver {
//   public:
//       Result<PlumeResolvedCollection>
//       ResolveCollection(StringView collectionNamespace) const noexcept override { ... }
//   };
//   request.collections = &collections;
namespace rocks {

class PlumeCollectionResolver {
public:
    virtual ~PlumeCollectionResolver() noexcept = default;

    // collectionNamespace(NPC. 없이 — ASCII 대소문자 무시로 비교)의 컬렉션을 돌려준다. 같은
    // namespace는 철자가 달라도 늘 같은 답이다(결과 기억은 구현 몫).
    // 오류: 그 namespace 컬렉션이 없으면 NotFound, 둘 이상이면(대소문자만 다른 것 포함)
    // AlreadyExists, 컬렉션이 잘못됐으면 CorruptData(namespace가 비었거나 '.'를 담음, 매개변수
    // 이름이 NPC.<namespace>.로 시작하지 않거나 그 뒤가 빔, 이름 겹침, static·등록되지 않은 타입),
    // 할당 실패는 OutOfMemory(컴파일 실패). 그 밖의 오류는 잘못됨과 같다(원인 로그는 구현이
    // 남긴다).
    virtual Result<PlumeResolvedCollection>
    ResolveCollection(StringView collectionNamespace) const noexcept = 0;
};

} // namespace rocks
