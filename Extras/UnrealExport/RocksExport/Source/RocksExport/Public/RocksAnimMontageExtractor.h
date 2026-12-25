#pragma once

#include "CoreMinimal.h"

class UAnimMontage;
struct FRocksAssetBody;

// montage 추출이다(UnrealExchange 21.4절).
//
// - settings: UAnimMontage UPROPERTY 덤프(블렌드·RateScale·SyncGroup 등). data에 풀어 쓰는 값(SlotAnimTracks·
//   CompositeSections·Notifies·AnimNotifyTracks·커브·데이터 모델)은 뺀다.
// - data: 슬롯 트랙과 세그먼트, 섹션(시작 시간 순), 이벤트(branching point면 immediate), 이벤트 트랙 이름, float 커브.
// - 진단: 배율 0이라 UE의 속도에 맞춰 바꾼 세그먼트는 SegmentPlayRateReplaced(warning), 클립 배율이 0이라 맞출 수
//   없는 세그먼트는 SegmentClipRateZero(warning), transform 커브가 있으면
//   MontageTransformCurves(info — UE도 montage의 transform 커브를 쓰지 않는다).
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksAnimMontageExtractor
{
public:
	static void Extract(UAnimMontage& Montage, FRocksAssetBody& OutBody);
};
