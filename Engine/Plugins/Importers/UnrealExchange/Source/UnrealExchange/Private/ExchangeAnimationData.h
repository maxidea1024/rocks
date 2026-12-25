#pragma once

#include <AnimationTools/ClipImportCurve.h>
#include <AnimationTools/ClipImportEvent.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Json.h>
#include <Curves/TangentCurve.h>

#include "ExchangeMeshCommon.h"

// 교환 애니메이션 에셋(AnimSequence, AnimMontage)의 data가 같은 모양으로 담는 이벤트와 커브를
// 읽는다(Docs/Design/UnrealExchange 7.1절 2·3번, 21.4절). UnrealExchange 모듈 안에서만 쓴다.
//
// 형식 위반은 모두 CorruptBundle / CorruptData(detail = 그 배열 번호, 배열이 아니면 0)다.
namespace rocks::exchange_detail {

// 커브 항목의 flags(UE EAnimAssetCurveFlags)를 편집·메타데이터·끔으로 읽는다.
struct ExchangeCurveFlags {
    bool editable = false;
    bool metadata = false;
    bool disabled = false;
};

bool ReadExchangeCurveFlags(JsonValue item, ExchangeCurveFlags& out) noexcept;

// data.curves(float 커브 배열)를 읽는다. 값은 values에, 이름과 표시는 curves에 같은 번호로 더한다.
// values가 자라며 옮겨지므로 curves[i].curve는 비워 둔다 — 다 읽은 뒤 호출자가 잇는다.
Result<void> ReadExchangeFloatCurves(ExchangeMeshContext& context, JsonValue data,
                                     Array<TangentCurve>& values,
                                     Array<ClipImportCurve>& curves) noexcept;

// data.events와 data.eventTracks를 읽는다(이름은 문서를 가리킨다). objectPath는 로그에 쓴다.
// 거르기 필드가 없는 옛 묶음의 이벤트는 기본값을 쓰고 로그를 남긴다.
Result<void> ReadExchangeEvents(ExchangeMeshContext& context, JsonValue data, StringView objectPath,
                                Array<ClipImportEvent>& events,
                                Array<StringView>& eventTracks) noexcept;

} // namespace rocks::exchange_detail
