#pragma once

#include "CoreMinimal.h"

class UIKRigDefinition;
struct FRocksAssetBody;

// IK rig(UIKRigDefinition) 추출이다(UnrealExchange 25.3절).
//
// - settings: UPROPERTY 덤프다. data에 쓰는 목표, 솔버, 리타깃 사슬과, 미리 보기 메시에서 다시 구하는 스켈레톤은 뺀다.
// - data: 목표(goals), 솔버(solvers — UE 구조의 경로와 덤프), 뺀 본(excludedBones), 골반과 루트 본, 사슬(chains)이다.
//   순서는 UE 배열 순서다. 솔버 목록은 FInstancedStruct라 일반 덤프에 내용이 나오지 않아 여기에 쓴다.
//
// UE 5.6 전에 만든 rig는 UE가 로드하면서 바꾼 솔버를 쓴다. 에셋을 고치지 않는다. 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksIkRigExtractor
{
public:
	static void Extract(UIKRigDefinition& Rig, FRocksAssetBody& OutBody);
};
