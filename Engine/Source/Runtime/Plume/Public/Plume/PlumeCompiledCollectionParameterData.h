#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 시스템 컴파일 결과가 읽는 매개변수 컬렉션 매개변수 하나다(Docs/Design/Plume/
// 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.7절 — ParameterLayouts 구역의
// 컬렉션 매개변수 표). uniform·매개변수 근원 Collection의 index와 포트 근원 Collection의 이름이
// 이 표를 가리킨다.
// - collection: 컬렉션 표 번호다.
// - name: 전체 이름 NPC.<namespace>.<이름>이다(표 안에서 ASCII 대소문자 무시로 겹치지 않음).
// - type: 타입이다(static 아님 — 포트 타입이면 포트 근원이 쓴다).
//
// 사용 예:
//   const PlumeCompiledCollectionParameterData& parameter =
//       data.collectionParameters[uniform.source.index];
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
namespace rocks {

struct PlumeCompiledCollectionParameterData {
    explicit PlumeCompiledCollectionParameterData(Allocator& allocator) noexcept : name(allocator) {
    }

    int32 collection = -1;
    String name;
    PlumeTypeId type;
};

} // namespace rocks
