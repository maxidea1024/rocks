#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// 추출한 JSON을 보는 자기 시험의 도우미다. 이름이 겹치지 않게 시험 파일의 namespace 안에서 using으로 쓴다.
namespace RocksExportSelfTestJson
{
	inline void Expect(TArray<FString>& Errors, bool bCondition, const FString& What)
	{
		if (!bCondition)
		{
			Errors.Add(What);
		}
	}

	inline TSharedPtr<FJsonObject> Parse(const TArray<uint8>& Bytes)
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		TSharedPtr<FJsonObject> Object;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::ConstructFromPtrSize(Converted.Get(), Converted.Length())), Object) ? Object : nullptr;
	}

	inline bool IsNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double Value)
	{
		double Found = 0.0;
		return Object->TryGetNumberField(Key, Found) && FMath::IsNearlyEqual(Found, Value, 1.0e-6);
	}

	inline bool IsText(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, const TCHAR* Value)
	{
		FString Found;
		return Object->TryGetStringField(Key, Found) && Found == Value;
	}

	inline bool IsFlag(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, bool bValue)
	{
		bool bFound = !bValue;
		return Object->TryGetBoolField(Key, bFound) && bFound == bValue;
	}

	inline TArray<TSharedPtr<FJsonObject>> Objects(const TSharedPtr<FJsonObject>& Owner, const TCHAR* Key)
	{
		TArray<TSharedPtr<FJsonObject>> Result;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (Owner->TryGetArrayField(Key, Items))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				Result.Add(Item->AsObject());
			}
		}

		return Result;
	}
}
