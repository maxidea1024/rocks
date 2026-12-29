#pragma once

#include "CoreMinimal.h"

class FRocksJsonWriter;
class FRocksPropertyDumper;
class FRocksRigTypeTable;
struct FControlRigAssetStrongReference;
struct FModularRigModel;
struct FRigModuleReference;
struct FRocksAssetBody;

// 조립 rig의 모듈과 커넥터의 연결을 쓴다(UnrealExchange 28.3절 modules, connections). 값과 이음의 타입은 모듈 rig를 열어 안다.
// 그래서 Rocks는 조립 rig의 문서만으로 변수를 칸으로 펼칠 수 있다.
class FRocksRigModuleWriter
{
public:
	// 쓴 타입은 InTypes에, 모듈 rig의 참조와 진단은 InBody에 더한다. 모두 이 객체보다 오래 산다.
	FRocksRigModuleWriter(const FModularRigModel& InModel, FRocksPropertyDumper& InDumper, FRocksRigTypeTable& InTypes, FRocksAssetBody& InBody);

	// 모듈의 배열을 UE의 차례로 쓴다.
	void WriteModules(FRocksJsonWriter& Writer);

	// 연결의 배열을 쓴다.
	void WriteConnections(FRocksJsonWriter& Writer);

private:
	void WriteModule(const FRigModuleReference& Module, FRocksJsonWriter& Writer);
	// 덮어쓴 값이 있는 변수마다 덮어쓴 뒤의 값 전체를 쓴다.
	void WriteOverrides(const FRigModuleReference& Module, const FControlRigAssetStrongReference& Rig, FRocksJsonWriter& Writer);
	void WriteBindings(const FRigModuleReference& Module, const FControlRigAssetStrongReference& Rig, FRocksJsonWriter& Writer);
	// 읽지 못해 뺀 것을 알린다.
	void AddUnreadable(const FRigModuleReference& Module, const FString& What);

	const FModularRigModel& Model;
	FRocksPropertyDumper& Dumper;
	FRocksRigTypeTable& Types;
	FRocksAssetBody& Body;
};
