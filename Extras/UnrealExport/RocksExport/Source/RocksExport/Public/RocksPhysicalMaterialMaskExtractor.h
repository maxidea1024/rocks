#pragma once

#include "CoreMinimal.h"

class FRocksBundleWriter;
class UPhysicalMaterialMask;
struct FRocksAssetBody;

// 물리 재질 마스크 추출이다(UnrealExchange 19.4절).
//
// - settings: UPhysicalMaterialMask UPROPERTY 덤프(11.5절 — UVChannelIndex, AddressX, AddressY). MaskTexture는 뺀다. UE가
//   마스크와 같은 패키지에 두는 텍스처라 따로 내보낼 에셋이 아니다.
// - data.mask: MaskTexture의 원본이다. 모양은 텍스처의 data.source와 같다. 그림이 없는 마스크는 null이다.
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksPhysicalMaterialMaskExtractor
{
public:
	// 본문을 만든다. blob 쓰기 실패만 false와 OutError다. 그림의 문제는 진단으로 남긴다.
	static bool Extract(UPhysicalMaterialMask& Mask, FRocksBundleWriter& Bundle, FRocksAssetBody& OutBody, FString& OutError);
};
