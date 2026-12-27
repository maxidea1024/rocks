#pragma once

#include "CoreMinimal.h"

class UIKRetargeter;
struct FRocksAssetBody;

// IK 리타기터(UIKRetargeter) 추출이다(UnrealExchange 26.3절).
//
// - settings: UPROPERTY 덤프다. 아래처럼 data에 쓰는 것은 뺀다.
// - data: 리타깃 pose, op, 프로필, 오버라이드 묶음, 변수, 고른 pose와 프로필이다. op과 설정은 FInstancedStruct, 변수는
//   FInstancedPropertyBag이라 일반 덤프에 내용이 나오지 않아 여기에 쓴다. IK op에는 그 rig의 목표가 가진 세기를 함께 쓴다.
//
// 오버라이드의 값은 UE가 글자로 적은 것을 그 칸의 타입으로 읽어 쓴다. 읽을 수 없으면 값을 쓰지 않는다.
// UE 5.6 전에 만든 에셋은 UE가 로드하면서 바꾼 op을 쓴다. 에셋을 고치지 않는다. 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksIkRetargeterExtractor
{
public:
	static void Extract(UIKRetargeter& Retargeter, FRocksAssetBody& OutBody);
};
