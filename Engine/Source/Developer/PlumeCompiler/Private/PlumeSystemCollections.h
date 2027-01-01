#pragma once

#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCollectionResolver.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>

// 매개변수 컬렉션 읽기("NPC.<namespace>.<이름>")를 찾는 공용 도움 함수다(Docs/Design/Plume/
// 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.5절 규칙 3a). 결합·포트 근원·
// 코드 노드가 같은 규칙을 쓴다. 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 찾기 결과 종류다. Found가 아니면 매개변수 컬렉션 메시지 하나가 된다.
enum class PlumeCollectionLookupStatus : uint8 {
    Found,
    // 이름이 "NPC."로 시작하지만 namespace가 없거나 비었다(ParameterCollectionNotFound).
    BadName,
    // 찾기가 NotFound로 답했다(찾기가 null인 경우 포함).
    Missing,
    // 찾기가 AlreadyExists로 답했다.
    Ambiguous,
    // 찾기가 그 밖의 오류로 답했다.
    Invalid,
    // 컬렉션은 찾았지만 그 이름의 매개변수가 없다(ParameterCollectionParameterMissing).
    ParameterMissing
};

// 찾기 결과다. collection은 Missing·Ambiguous·Invalid·BadName이 아니면 찾은 컬렉션이고,
// parameter는 Found면 그 선언(찾기 구현이 쥔 배열 안)이다.
struct PlumeCollectionLookup {
    PlumeCollectionLookupStatus status = PlumeCollectionLookupStatus::Missing;
    PlumeResolvedCollection collection;
    const PlumeUserParameterDecl* parameter = nullptr;
};

// text가 컬렉션 읽기 이름인가: "NPC."로 시작한다(대소문자 구분 — 번역기 외부 이름 규칙).
bool IsPlumeCollectionName(StringView text) noexcept;

// text(IsPlumeCollectionName)의 매개변수를 찾는다. namespace는 "NPC." 다음부터 다음 '.' 앞이고,
// 매개변수는 선언 이름이 text와 Name 규칙(ASCII 대소문자 무시)으로 같은 것이다. 타입은 보지
// 않는다(부르는 쪽이 비교한다). 오류: 찾기의 OutOfMemory만(그 밖의 찾기 오류는 Invalid다).
Result<PlumeCollectionLookup> LookupPlumeCollection(const PlumeCollectionResolver* resolver,
                                                    const NamePool& names,
                                                    StringView text) noexcept;

// status의 ParameterCollectionNotFound detail 글이다(영어 — 12.11.5절). Found·ParameterMissing이면
// 빈 글이다.
StringView PlumeCollectionProblemDetail(PlumeCollectionLookupStatus status) noexcept;

// 찾은 매개변수를 result의 컬렉션 표·컬렉션 매개변수 표에 더하고(이미 있으면 그 줄) 매개변수 표
// 번호를 돌려준다. 컬렉션은 asset으로, 매개변수는 (컬렉션, 이름 — Name 규칙)으로 같은 줄을 찾는다.
// 오류: OutOfMemory·이름 pool 조회 실패.
Result<int32> AddPlumeCollectionParameter(NamePool& names, const PlumeCollectionLookup& found,
                                          PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
