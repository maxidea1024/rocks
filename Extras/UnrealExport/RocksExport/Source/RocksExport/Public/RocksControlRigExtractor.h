#pragma once

#include "CoreMinimal.h"

struct FRocksAssetBody;

// Control Rig 추출이다(UnrealExchange 27.3절). UE의 두 에셋 클래스(옛 UControlRigBlueprint, 5.8의 UControlRigRuntimeAsset)를 같은
// 형식으로 쓴다.
//
// - settings: 미리 보기 메시, 본을 가져온 에셋, 모양의 묶음, 모듈 설정이다. 두 클래스의 프로퍼티가 크게 달라 이름을 정해 쓴다.
// - data: rig의 종류, 요소, 변수, 그래프, 모듈, 모듈의 연결이다. 에셋의 내용이 그래프와 계층 객체 안에 있어 덤프로는 나오지 않는다.
//
// 낡은 노드는 사본에서 새 노드로 올려 쓴다(FRocksRigGraphWriter). 에셋을 고치지 않는다. 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksControlRigExtractor
{
public:
	// 교환 클래스 이름이다. 두 클래스가 모두 이 이름으로 나간다.
	static const TCHAR* const ClassName;

	// Asset이 편집할 내용을 가진 Control Rig가 아니면 false다(편집기 데이터가 없는 쿠킹된 에셋 등).
	static bool Extract(UObject& Asset, FRocksAssetBody& OutBody);

	// 함수의 주인이나 모듈을 가리키는 경로를 에셋의 경로로 바꾼다. UE는 생성한 클래스(/Game/A.A_C)나 하위 객체로 가리키기도 한다.
	static FString AssetPathOf(const FSoftObjectPath& Path);
};
