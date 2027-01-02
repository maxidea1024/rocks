#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 자산에 저장한 매개변수 하나의 타입을 찾고 저장 형식과 값을 검사한다(Docs/Design/Plume/
// 04-AssetModel.ko.md 4.11.2절). LoadPlumeParameters와 매개변수 컬렉션 레이아웃(12.12.3절)이 같은
// 규칙을 쓴다.
//
// 사용 예:
//   auto type = PlumeCheckStoredParameter(stored, names);
//   if (!type) { /* 자산이 잘못됨 */ }
//
// 오류(매개변수 이름을 담은 Error 로그와 함께): pool에서 이름을 읽지 못함(그 pool의 오류), 모르는
// 타입 이름 NotFound, 저장소에 넣을 수 없는 타입 InvalidArgument, 값 byte 수가 타입과 다름·bool·
// enum 값이 그 타입의 값이 아님 CorruptData.
ROCKS_PLUME_API Result<PlumeTypeId> PlumeCheckStoredParameter(const PlumeStoredParameter& stored,
                                                              NamePool& names) noexcept;

// 저장 값 byte 수다(position은 원값 double 3개 24 byte, Object·DataPort는 0, 그 밖은 타입 layout의
// 값 크기). 전제: type은 등록된 타입이다.
ROCKS_PLUME_API usize PlumeStoredValueBytes(PlumeTypeId type) noexcept;

// 객체 표에 자리를 갖는 타입(Object·DataPort)인가. 전제: type은 등록된 타입이다.
ROCKS_PLUME_API bool PlumeStoredHoldsObject(PlumeTypeId type) noexcept;

} // namespace rocks
