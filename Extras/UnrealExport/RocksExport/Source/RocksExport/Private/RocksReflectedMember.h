#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

// UE가 밖에 열지 않은 UPROPERTY 멤버를 리플렉션으로 얻는다. T는 그 멤버의 C++ 타입이다. 이름이 바뀌었으면 멈춘다.
//
//   TMap<FName, FRetargetProfile>& Profiles = RocksReflectedMember<TMap<FName, FRetargetProfile>>(Retargeter, TEXT("Profiles"));
template <class T>
T& RocksReflectedMember(UObject& Object, const TCHAR* Name)
{
	const FProperty* Property = FindFProperty<FProperty>(Object.GetClass(), Name);
	check(Property != nullptr && Property->GetSize() == sizeof(T));
	return *Property->ContainerPtrToValuePtr<T>(&Object);
}
