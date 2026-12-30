#pragma once

#include <AnimationTools/ClipImportAttribute.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Json.h>
#include <UnrealExchange/ExchangeAttributeValues.h>

#include "ExchangeMeshCommon.h"

// 교환 클립의 애니메이션 속성을 읽는다(Docs/Design/UnrealExchange 7.2절 9번). UnrealExchange 모듈
// 안에서만 쓴다.
namespace rocks::exchange_detail {

// data.attributes를 읽는다. 값은 values에, 그것을 가리키는 명세는 attributes에 더한다. values를
// 그대로 두거나 통째로 옮기는 동안 attributes를 쓸 수 있다. end는 클립의 길이(초)다.
//
// 클립 밖의 키는 잘라 낸다. Rocks가 담을 수 없는 속성(여섯 타입이 아닌 struct, 이름이나 키가 없음,
// 시각이 커지지 않음, 유한하지 않은 값, 너무 긴 글이나 너무 많은 키, ClipMaxAttributes를 넘은 것)은
// 건너뛰고 이름과 까닭을 로그로 남긴 뒤 skipped에 더한다. objectPath는 로그에 쓴다. 오류: 형식이
// 틀리거나 본, 이름, 타입이 같은 속성이 둘이면 CorruptBundle / CorruptData(detail = 배열 번호,
// 배열이 아니면 0), 할당 실패.
Result<void> ReadExchangeAttributes(ExchangeMeshContext& context, JsonValue data,
                                    StringView objectPath, float end,
                                    Array<ExchangeAttributeValues>& values,
                                    Array<ClipImportAttribute>& attributes,
                                    uint32& skipped) noexcept;

} // namespace rocks::exchange_detail
