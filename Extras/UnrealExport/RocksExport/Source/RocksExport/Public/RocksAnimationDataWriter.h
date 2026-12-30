#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimCurveTypes.h"

class FRocksJsonWriter;
class FRocksPropertyDumper;
class UAnimMontage;
class UAnimSequenceBase;
struct FAnimatedBoneAttribute;
struct FAnimLinkableElement;
struct FRichCurve;

// 애니메이션 클립, montage, 커브 에셋이 같이 쓰는 data 조각이다(UnrealExchange 7.1절 2–5번, 21.3–21.4절).
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksAnimationDataWriter
{
public:
	// FRichCurve 하나를 7.1절 커브 객체로 쓴다({ "keys", "preInfinityExtrap", "postInfinityExtrap", "defaultValue" }).
	static void WriteRichCurve(const FRichCurve& Curve, FRocksJsonWriter& Writer);

	// 열린 객체에 커브의 "name"과 "flags"를 쓴다.
	static void WriteCurveFlags(const FAnimCurveBase& Curve, FRocksJsonWriter& Writer);

	// 열린 객체에 "curves" 배열을 쓴다.
	static void WriteFloatCurves(TConstArrayView<FFloatCurve> Curves, FRocksJsonWriter& Writer);

	// 열린 객체에 "attributes" 배열을 쓴다(7.1절 10번). 본, 이름, 타입 순이다. UE가 기본으로 주는 여섯 타입이 아니면
	// "type"에 struct의 경로를 쓰고 키는 쓰지 않는다. 돌려주는 값은 그런 속성의 수다.
	static int32 WriteAttributes(TConstArrayView<FAnimatedBoneAttribute> Attributes, FRocksJsonWriter& Writer);

	// 열린 객체에 섹션이나 이벤트의 "linkMethod"와 "linkSlot"(슬롯 이름, 번호가 범위 밖이면 null)을 쓴다.
	static void WriteLink(const UAnimMontage& Montage, const FAnimLinkableElement& Element, FRocksJsonWriter& Writer);

	// 열린 객체에 "events"와 "eventTracks"를 쓴다. notify 객체가 가리키는 참조는 Dumper에 모인다. bMontage면
	// 이벤트마다 "immediate"(UE branching point)와 WriteLink의 키를 더한다.
	static void WriteEvents(const UAnimSequenceBase& Asset, bool bMontage, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer);
};
