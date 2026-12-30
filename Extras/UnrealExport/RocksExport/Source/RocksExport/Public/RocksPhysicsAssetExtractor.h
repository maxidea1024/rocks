#pragma once

#include "CoreMinimal.h"

class UPhysicsAsset;
struct FRocksAssetBody;

// 물리 에셋 추출이다(UnrealExchange 22.1절).
//
// - settings: UPhysicsAsset UPROPERTY 덤프(11.5절). SkeletalBodySetups·ConstraintSetup의 하위 객체가 그 자리에
//   펼쳐진다. constraint의 DefaultInstance.ProfileInstance는 뺀다(편집기가 고른 프로필의 사본이라 정본이 아니다).
// - data.collisionDisabledPairs: UPROPERTY가 아닌 CollisionDisableTable을 [first, second](first < second) 목록으로,
//   번호 순으로 쓴다. body 범위 밖이거나 두 번호가 같은 옛 항목은 버리고 warning CollisionPairDropped를 남긴다.
// - data.constraintDefaults: constraint 순서 그대로, 프로필을 고르지 않았을 때의 값(FConstraintProfileProperties 덤프)이다.
//   UE가 저장할 때 DefaultInstance.ProfileInstance에 넣는 것과 같은 값이다. 빈 자리(null template)는 null이다.
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksPhysicsAssetExtractor
{
public:
	static void Extract(UPhysicsAsset& Asset, FRocksAssetBody& OutBody);
};
