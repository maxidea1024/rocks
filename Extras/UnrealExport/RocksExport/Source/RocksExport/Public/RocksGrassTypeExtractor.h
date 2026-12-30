#pragma once

#include "CoreMinimal.h"

class ULandscapeGrassType;
struct FRocksAssetBody;

// 지형 grass 종류 추출이다(UnrealExchange 23.1절).
//
// - settings: ULandscapeGrassType UPROPERTY 덤프(11.5절). GrassVarieties의 원소마다 FGrassVariety 전부다.
// - data.usesQualityLevels: 밀도와 두 거리를 품질 수준별 필드(…Quality)에서 읽는 프로젝트인지다(엔진 설정
//   UEngine::UseGrassVarityPerQualityLevels — 덤프만으로는 어느 필드가 쓰이는지 알 수 없다).
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksGrassTypeExtractor
{
public:
	static void Extract(ULandscapeGrassType& GrassType, FRocksAssetBody& OutBody);
};
