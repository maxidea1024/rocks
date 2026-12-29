#pragma once

#include "CoreMinimal.h"

class FRocksJsonWriter;
class UScriptStruct;

// 변수와 핀에 나온 구조와 열거형의 표를 쓴다(UnrealExchange 28.3절 types). 구조의 칸의 타입과 열거자의 수는 값의 덤프에 없어, 이것이
// 없으면 Rocks가 구조를 칸으로 펼치지 못한다.
//
//   FRocksRigTypeTable Types;
//   Types.Add(Pin->GetCPPTypeObject());
//   Types.Write(Writer);   // 경로의 차례로 [{path, kind, fields 또는 values}]
class FRocksRigTypeTable
{
public:
	// 구조면 칸의 구조와 열거형까지 따라가며 더한다. 클래스와 nullptr, 실행 핀의 구조는 더하지 않는다.
	void Add(const UObject* TypeObject);

	void Write(FRocksJsonWriter& Writer) const;

private:
	TMap<FString, const UObject*> Types;
};
