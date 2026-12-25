#pragma once

#include "CoreMinimal.h"

class UCurveFloat;
struct FRocksAssetBody;

// 스칼라 커브 에셋 추출이다(UnrealExchange 21.3절).
//
// - settings: UCurveFloat UPROPERTY 덤프(bIsEventCurve·AssetImportData). FloatCurve는 data에 쓰므로 뺀다.
// - data: { "curve": 7.1절 커브 객체 }.
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksCurveFloatExtractor
{
public:
	static void Extract(UCurveFloat& Curve, FRocksAssetBody& OutBody);
};
