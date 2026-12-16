#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

// 레벨 componentData 행 쿠커의 입력이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절 —
// LevelComponentDataCooker가 받는다). 레벨 쿠킹 처리기가 Cook 시작에서 에디터 행을 모두 읽어
// 풀고(native 편집 데이터), Cooked 본문에 실린 노드의 행마다 그 형의 쿠커에 이 입력을 준다.
//
// 사용 예(쿠커 안 — 이웃 행 byte 읽기):
//   const LevelComponentCookRow* east = input.Find(input.row->entity, eastPath);
//   if (east != nullptr) { ReadEdge(east->bytes); }
namespace rocks {

class AssetIndex;
class ObjectRegistry;

// 같은 레벨의 에디터 행 하나다(풀린 byte — 처리기가 쥔다, Cook 동안 유효).
//   entity  — 소유 Actor의 entityGuid(이 레벨 본문 값)
//   subPath — Actor 아래 객체 경로(빈 값이면 Actor 자신)
//   type    — 저장 때 그 노드의 TypeId
//   bytes   — native 편집 데이터(풀린 것 — 0 byte일 수 있다)
//   hash    — 에디터 행의 hash(푼 byte의 BLAKE3)
struct LevelComponentCookRow {
    Guid entity{};
    StringView subPath{};
    TypeId type{};
    Span<const uint8> bytes{};
    ContentHash hash{};
};

// 행 하나의 쿠킹 입력이다. 쿠커는 임시 Registry(registry)의 접근 범위 안에서 불린다 — node의
// 리플렉션 값은 그대로 읽고, 편집기 Registry(CookContext::registry — 의존 열기)를 쓰려면
// ObjectAccessScope(context.access)를 연다. 모든 포인터·span은 그 쿠커 호출 동안 유효하다(임시
// Registry는 다시 쓰기가 끝나면 닫힌다). node는 읽기 전용이다 — 쿠킹 본문은 이미 인코딩되어 고쳐도
// 들지 않는다.
struct ROCKS_LEVELASSETSEDITOR_API LevelComponentCookInput {
    // 이 행이다(rows 안).
    const LevelComponentCookRow* row = nullptr;
    // 에디터 componentData 표의 행 색인이다(진단 detail).
    usize rowIndex = 0;
    // 쿠커가 걸린 형이다(노드 형이거나 그 base — 쿠커는 base 사슬로 찾는다).
    TypeId cookerType{};
    // 임시 Registry와 그 접근 문맥, Strip·Cooked 인코딩을 마친 그 쿠킹의 노드다.
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    ObjectHandle node{};
    // 같은 레벨의 에디터 행 전체다(키 순 — Cooked 본문에 실리지 않은 노드의 행도 있다).
    Span<const LevelComponentCookRow> rows{};
    // 프로젝트 에셋 색인이다(CookContext::index — 쿠커가 의존 에셋 지문을 행 너겟 키에 쓴다: 7.5절
    // — index->FindById(id)의 fingerprint). null이 아니다(색인 없는 Cook은 InvalidArgument로
    // 시작하지 않는다). 쿠킹 동안 유효하다.
    const AssetIndex* index = nullptr;

    // (entity, subPath) 행을 rows에서 찾는다(이분 탐색 — 없으면 null). 이웃 가장자리를 읽는
    // 쿠커용이다(다른 레벨의 행은 없다 — 7.5절 LP-D24).
    const LevelComponentCookRow* Find(const Guid& entity, StringView subPath) const noexcept;
};

} // namespace rocks
