#include "ParityRecorder.h"

#include "Dom/JsonObject.h"

namespace ParityRecorderPrivate
{
	static FParityRecorder* GActive = nullptr;
}

FParityRecorder* FParityRecorder::Active()
{
	return ParityRecorderPrivate::GActive;
}

void FParityRecorder::Begin()
{
	Records.Reset();
	Step.Reset();
	ParityRecorderPrivate::GActive = this;
}

void FParityRecorder::End()
{
	if (ParityRecorderPrivate::GActive == this)
	{
		ParityRecorderPrivate::GActive = nullptr;
	}
}

void FParityRecorder::SetStep(const FString& InStep)
{
	Step = InStep;
}

void FParityRecorder::Add(const FString& Node, const TCHAR* Event, const TCHAR* Phase, const TCHAR* Result)
{
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("step"), Step);
	Record->SetStringField(TEXT("node"), Node);
	Record->SetStringField(TEXT("event"), Event);
	Record->SetStringField(TEXT("phase"), Phase);
	Record->SetStringField(TEXT("result"), Result);
	Records.Add(MakeShared<FJsonValueObject>(Record));
}

TArray<TSharedPtr<FJsonValue>> FParityRecorder::TakeRecords()
{
	return MoveTemp(Records);
}
