#pragma once

#include "CoreMinimal.h"

// UE의 rig 노드를 모두 적은 목록이다(UnrealExchange 28.3절). Rocks의 시험 자료 UnrealRigNodes.json이 이것이고, Rocks의 노드
// 대응표가 빠뜨린 노드와 핀이 없는지를 이 목록과 견준다(28.14절).
//
// 플러그인 RigVM, ControlRig, ControlRigSpline, FullBodyIK의 노드만 담는다. 노드마다 구조의 경로, 종류(Unit·Dispatch), 낡은 것인지,
// 낡았으면 무엇이 되는지, 핀(이름, 방향, 타입, 처음 값)을 적는다. 순서는 구조의 경로의 차례다.
class FRocksRigNodeList
{
public:
	// 목록을 JSON bytes로 만든다. 네 플러그인 가운데 켜지지 않은 것이 있으면 false다(OutError에 이름).
	static bool Build(TArray<uint8>& OutBytes, FString& OutError);

	// Build의 결과를 FilePath에 쓴다.
	static bool Save(const FString& FilePath, FString& OutError);
};
