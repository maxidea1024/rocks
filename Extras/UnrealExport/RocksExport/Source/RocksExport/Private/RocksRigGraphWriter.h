#pragma once

#include "CoreMinimal.h"
#include "RocksRigValueWriter.h"
#include "UObject/StrongObjectPtr.h"

class FRocksJsonWriter;
class FRocksPropertyDumper;
class FRocksRigTypeTable;
class IRigVMEditorAssetInterface;
class URigVMGraph;
class URigVMLibraryNode;
class URigVMNode;
class URigVMPin;
struct FRocksAssetBody;

// Control Rig의 그래프를 쓴다(UnrealExchange 27.3절 graphs). 이벤트 그래프, 함수의 그래프, 접은 그래프가 하나씩이다.
//
// UE의 낡은 노드는 로드할 때 저절로 새 노드가 되지 않는다. 그래서 그래프를 임시 패키지에 복제하고 그 사본에서 UE의 올리기
// (URigVMController::UpgradeNodes)를 부른 뒤 사본을 쓴다(CTRD64). 원래 에셋은 바뀌지 않는다. 올리다가 노드가 사라지면 그 그래프는
// 원본을 그대로 쓰고 RigUpgradeFailed를 남긴다.
//
// 순서: 그래프는 경로, 노드는 이름, 연결은 두 끝의 글자의 차례다. 게임 스레드에서 쓴다.
class FRocksRigGraphWriter
{
public:
	// AssetPath는 바깥 에셋의 경로다(같은 에셋의 함수를 부르는지 가린다). 핀과 지역 변수의 타입은 InTypes에 더한다. OutBody에는 진단과 함수의 주인(hard 참조)을 더한다.
	FRocksRigGraphWriter(IRigVMEditorAssetInterface& InAsset, const FString& InAssetPath, FRocksPropertyDumper& InDumper, FRocksRigTypeTable& InTypes, FRocksAssetBody& InBody);

	// 그래프의 배열 하나를 쓴다.
	void Write(FRocksJsonWriter& Writer);

private:
	// 쓸 그래프 하나다. Function은 함수의 그래프일 때만 있다.
	struct FEntry
	{
		FString Path;
		const TCHAR* Role = nullptr;
		const URigVMGraph* Graph = nullptr;
		const URigVMLibraryNode* Function = nullptr;
	};

	URigVMGraph* UpgradedCopy(URigVMGraph& Root);
	bool Upgrade(URigVMGraph& Graph);
	void Collect(const URigVMGraph& Graph, const FString& Path, const TCHAR* Role, const URigVMLibraryNode* Function, TArray<FEntry>& OutEntries) const;
	void WriteGraph(const FEntry& Entry, FRocksJsonWriter& Writer);
	void WriteFunction(const FEntry& Entry, FRocksJsonWriter& Writer);
	void WriteNode(const FEntry& Entry, const URigVMNode& Node, FRocksJsonWriter& Writer);
	void WriteNodeDetails(const FEntry& Entry, const URigVMNode& Node, FRocksJsonWriter& Writer);
	void WritePins(const FEntry& Entry, const URigVMNode& Node, bool bSameAssetFunction, FRocksJsonWriter& Writer);
	void WritePin(const FEntry& Entry, const URigVMPin& Pin, bool bSameAssetFunction, FRocksJsonWriter& Writer);
	void WriteLinks(const FEntry& Entry, FRocksJsonWriter& Writer);
	void Warn(const TCHAR* Code, const FString& Message);

	IRigVMEditorAssetInterface& Asset;
	FString AssetPath;
	FRocksRigValueWriter Values;
	FRocksAssetBody& Body;

	// 쓰는 동안 사본을 지킨다.
	TArray<TStrongObjectPtr<UObject>> Kept;
};
