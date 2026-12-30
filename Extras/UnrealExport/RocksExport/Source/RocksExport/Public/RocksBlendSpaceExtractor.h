#pragma once

#include "CoreMinimal.h"

class UBlendSpace;
struct FRocksAssetBody;

// Blend Space 추출이다(UnrealExchange 23.3절). 네 클래스(BlendSpace, BlendSpace1D, AimOffsetBlendSpace,
// AimOffsetBlendSpace1D)를 함께 다룬다.
//
// - settings: UPROPERTY 덤프다. data에 쓰는 표본(SampleData)과 UE가 표본에서 계산해 저장하는 값, 편집기의 분석 설정은 뺀다.
// - data: 축 수(axisCount)와 표본(samples — 클립, 위치, 배율, 한 장의 시간, 반전, 유효한지)이다. 순서는 UE 배열 순서다.
// - 진단: 쓰지 않는 축의 값이 0이 아닌 표본이 있으면 BlendSampleAxisDropped(warning)다.
//
// 에셋을 고치지 않는다. 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksBlendSpaceExtractor
{
public:
	// ClassName(U 접두 없음)이 위 네 클래스 가운데 하나인지다.
	static bool IsBlendSpaceClass(const FString& ClassName);

	static void Extract(UBlendSpace& BlendSpace, FRocksAssetBody& OutBody);
};
