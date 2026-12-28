#pragma once

#include "CoreMinimal.h"

class USkeletalMeshLODSettings;
struct FRocksAssetBody;

// 스킨 메시 LOD 설정 에셋 추출이다(UnrealExchange 27.1절).
//
// - settings: USkeletalMeshLODSettings UPROPERTY 덤프(MinLod, LODGroups와 스트리밍 값).
// - data: 비어 있다. 구울 클립(BakePose)은 의존에 들어간다.
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksSkeletalMeshLodSettingsExtractor
{
public:
	static void Extract(USkeletalMeshLODSettings& LodSettings, FRocksAssetBody& OutBody);
};
