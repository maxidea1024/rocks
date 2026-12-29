#pragma once

#include "CoreMinimal.h"

class FRocksJsonWriter;
class FRocksPropertyDumper;
class FRocksRigTypeTable;
class URigVMPin;
struct FRigVMGraphVariableDescription;

// RigVM이 글자로 가진 값을 구조로 적는다(UnrealExchange 28.3절). UE의 글자를 그 타입의 프로퍼티로 읽어 들인 뒤 11.5절의 덤프로
// 쓴다. 그래서 Rocks는 UE의 글자 문법을 몰라도 된다.
//
// 값을 쓸 수 있을 때만 "value" 키를 쓴다. 읽지 못했으면 아무것도 쓰지 않고 false다(호출자가 진단을 낸다).
// 게임 스레드에서 쓴다.
class FRocksRigValueWriter
{
public:
	// 쓴 타입은 Types에 더한다. 둘 다 이 객체보다 오래 산다.
	FRocksRigValueWriter(FRocksPropertyDumper& InDumper, FRocksRigTypeTable& InTypes);

	// 타입의 세 키를 쓴다: 배열이면 원소의 타입 이름인 "type", 구조나 열거형의 경로인 "typeObject", "isArray".
	void WriteType(const FString& CppType, const UObject* TypeObject, FRocksJsonWriter& Writer);

	// WriteType과 같지만 타입을 표에 더하지 않는다.
	static void WriteTypeKeys(const FString& CppType, const UObject* TypeObject, FRocksJsonWriter& Writer);

	// 변수의 타입의 세 키를 쓴다.
	void WriteVariableType(const FRigVMGraphVariableDescription& Variable, FRocksJsonWriter& Writer);

	// 변수 하나를 객체로 쓴다(rig의 변수와 함수의 지역 변수). 값을 읽지 못했으면 "value"가 없는 객체를 쓰고 false다.
	bool WriteVariable(const FRigVMGraphVariableDescription& Variable, FRocksJsonWriter& Writer);

	// 타입 이름(FString("TArray<FVector>") 같은 것)과 타입 객체로 정한 값 Text를 "value"로 쓴다. 빈 글자는 그 타입의 처음 값이다.
	// RigVM이 담지 못하는 타입(맵, 플러그인이 없는 구조)이면 false다.
	bool WriteText(const FString& CppType, UObject* TypeObject, const FString& Text, FRocksJsonWriter& Writer);

	// 핀의 값을 "value"로 쓴다. 하위 핀의 값까지 모은 것이다. UE가 구조 안의 따옴표를 가리지 않으므로, 글자열에 따옴표나 역슬래시가
	// 있거나 전체를 읽지 못하면 하위 핀을 하나씩 읽는다.
	bool WritePin(const URigVMPin& Pin, FRocksJsonWriter& Writer);

private:
	bool WriteValue(const FString& CppType, UObject* TypeObject, const FString& Text, FRocksJsonWriter& Writer, bool bWriteKey);
	bool WritePinParts(const URigVMPin& Pin, FRocksJsonWriter& Writer);

	FRocksPropertyDumper& Dumper;
	FRocksRigTypeTable& Types;
};
