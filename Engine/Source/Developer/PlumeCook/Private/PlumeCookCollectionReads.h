#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

// 시스템 쿠킹이 읽을 수 있는 매개변수 컬렉션 namespace를 색인 태그에서 모은다(Docs/Design/Plume/
// 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.9절 "시스템 처리기의 색인
// 따라가기"). 처리기의 AppendIndexedCookDependencies와 쿠킹 찾기의 미리 열기 목록이 같은 함수를
// 써서 둘이 어긋나지 않는다.
//
// 사용 예:
//   PlumeCookCollectionReads reads(allocator);
//   if (auto walked = CollectPlumeCookCollectionReads(entry, index, reads); !walked) {...}
//   for (const String& space : reads.spaces) { ... }   // ASCII 소문자, byte 순
//
// 스레드: 색인을 읽기만 한다(여러 스레드가 동시에 불러도 된다).
namespace rocks {

struct PlumeCookCollectionReads {
    explicit PlumeCookCollectionReads(Allocator& allocator) noexcept : spaces(allocator) {
    }

    // 읽는 namespace다(ASCII 소문자, byte 순, 겹침 없음).
    Array<String> spaces;
    // 돈 항목 모두에 PlumeCollectionReadVersion 표지가 있는가다(없으면 PU11a1 전에 저장된 에셋이
    // 있다 — 진단 문구가 다시 저장하라고 알린다).
    bool allMarked = true;
};

// entry 자신과 entry에서 Build 의존을 따라 닿는 PlumeScript 항목(한 번씩, 닫힘)의
// PlumeCollectionRead 태그 값을 out에 모은다. Hard 간선과 스크립트가 아닌 항목은 따라가지 않는다.
// 색인에 없거나 같은 id가 여럿인 Build 대상은 건너뛴다(쿠커가 따로 진단한다). out을 비우고 채운다.
// 오류: 할당 실패, 색인 조회의 그 밖의 오류.
ROCKS_PLUMECOOK_API Result<void>
CollectPlumeCookCollectionReads(const AssetIndexEntry& entry, const AssetIndex& index,
                                PlumeCookCollectionReads& out) noexcept;

} // namespace rocks
